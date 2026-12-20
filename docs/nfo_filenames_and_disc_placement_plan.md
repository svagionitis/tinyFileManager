# Configurable NFO Filenames & Disc Placement Implementation Plan

> Detailed engineering plan for **Section 2.3 (Configurable NFO Filenames & Disc Placement)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md).

## 1. Objective

Enforce tinyMediaManager-compatible NFO filename selection and optical-disc folder placement rules across all 3 tiers (`MediaCore`, `FileManagerQt`, `tfm-gui`, `tfm-cli`, `tfm-tui`):

1. **Multi-Filename NFO Output:** Support writing one or more configured movie NFO filenames per movie (`<stem>.nfo`, `movie.nfo`, disc-specific `VIDEO_TS.nfo`/`index.nfo`, and `<folder>.nfo`).
2. **Optical-Disc Placement (`VIDEO_TS` / `BDMV` / `.iso`):** Automatically detect DVD (`VIDEO_TS/`), Blu-ray (`BDMV/`), and ISO disc layouts and place NFOs either inside the disc subfolder (`VIDEO_TS/VIDEO_TS.nfo`, `BDMV/index.nfo` — Kodi standard) or in the movie root folder (`<movieDir>/VIDEO_TS.nfo`, `<movieDir>/index.nfo`, `<movieDir>/movie.nfo` — Jellyfin/Plex style).
3. **Multi-Movie Directory Safety Guard:** Automatically suppress generic `movie.nfo` and `<folder>.nfo` writes when multiple movies share the same flat directory, falling back to `<stem>.nfo` so sibling movies never overwrite each other.
4. **Indexer Discovery & Precedence:** Attach and parse `VIDEO_TS/VIDEO_TS.nfo` and `BDMV/index.nfo` during `MediaLibraryIndexer::indexMovies()` with deterministic precedence when multiple NFOs coexist.
5. **Cross-Client Parity & Persistence:** Persist settings in `movies.json` (`MoviesConfig`), wire into `BatchMediaRunner`, `FileManagerController`, `ScanSettingsDialog`, `NfoToolsDialog`, `tfm-cli`, and `tfm-tui`.

---

## 2. Architecture & Data Flow

### ASCII Diagram

```
+-------------------------------------------------------------------------------+
|               CONFIGURABLE NFO FILENAMES & DISC PLACEMENT                     |
|                                                                               |
|  [movies.json (MoviesConfig)]                                                 |
|    • nfoFilenames: ["<stem>.nfo", "movie.nfo", "disc", "<folder>.nfo"]        |
|    • discNfoPlacement: "disc-subfolder" | "movie-root"                        |
|    • skipGenericNfoMultiMovie: true                                           |
|          │                                                                    |
|          ▼                                                                    |
|  [Tier 1: libs/MediaCore/NfoNamingPolicy.{h,cpp}]  (Pure C++17, Zero Qt)      |
|    • detectDiscLayout(relPath) noexcept (0-heap: None/DvdVideoTs/Bdmv/Iso)    |
|    • resolveMoviePaths(movie, policy, isMultiMovieDir) -> vector<relPath>     |
|    • selectPrimaryNfo(nfoPaths, movie, policy) -> preferred existing NFO      |
|          │                                                                    |
|          ├──────────────────────────┬───────────────────────────┐             |
|          ▼                          ▼                           ▼             |
|  [MediaLibraryIndexer]      [BatchMediaRunner]         [Tier 2/3 Clients]     |
|   • Attach disc NFOs         • Detect multi-movie dirs  • FileManagerCtrl     |
|   • Parse by precedence      • Atomic multi-NFO write   • ScanSettingsDialog  |
|                                                         • NfoToolsDialog      |
|                                                         • tfm-cli / tfm-tui   |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    CFG["MoviesConfig (movies.json)"] --> POL["NfoNamingPolicy (Tier 1 MediaCore)"]
    POL --> DISC{"detectDiscLayout(relPath)"}

    DISC -->|DvdVideoTs| DVD["VIDEO_TS/VIDEO_TS.nfo or root/VIDEO_TS.nfo"]
    DISC -->|BluRayBdmv| BDMV["BDMV/index.nfo or root/index.nfo"]
    DISC -->|IsoImage / None| REG["&lt;stem&gt;.nfo / movie.nfo / &lt;folder&gt;.nfo"]

    DVD & BDMV & REG --> GUARD{"isMultiMovieDir && skipGeneric?"}
    GUARD -->|Yes| FALLBACK["Drop movie.nfo / &lt;folder&gt;.nfo -> &lt;stem&gt;.nfo"]
    GUARD -->|No| TARGETS["Deduplicated RelativePath List"]
    FALLBACK --> TARGETS

    TARGETS --> BATCH["BatchMediaRunner::writeMovieNfos"]
    TARGETS --> CTRL["FileManagerController::writeMovieNfo / previewNfoPaths"]
    POL --> IDX["MediaLibraryIndexer::indexMovies (disc NFO discovery)"]
```

---

## 3. Detailed Component Design

### 3.1 Tier 1 — `NfoNamingPolicy` (`libs/MediaCore/NfoNamingPolicy.{h,cpp}`)

Zero Qt, strict `<cstdint>` / `<cstddef>` IWYU, no `std::regex`, function names `< 30` chars:

1. **Enums & Value Object:**
   - `enum class MovieNfoFilename : std::uint8_t`:
     - `FilenameNfo` (`"<stem>.nfo"` — strips stacking suffixes such as `CD1`, `Part 1`, `Disc 1` before appending `.nfo`)
     - `MovieNfo` (`"movie.nfo"`)
     - `DiscFolderNfo` (`"disc"` — `VIDEO_TS.nfo` for DVD, `index.nfo` for Blu-ray, falls back to `<stem>.nfo` for non-disc movies)
     - `DirectoryNfo` (`"<folder>.nfo"` — uses immediate movie parent directory name)
   - `enum class DiscNfoPlacement : std::uint8_t`:
     - `DiscSubfolder` (`"disc-subfolder"` — `MovieDir/VIDEO_TS/VIDEO_TS.nfo` and `MovieDir/BDMV/index.nfo`)
     - `MovieRoot` (`"movie-root"` — `MovieDir/VIDEO_TS.nfo` and `MovieDir/index.nfo`)
   - `enum class DiscLayoutKind : std::uint8_t`:
     - `None`, `DvdVideoTs`, `BluRayBdmv`, `IsoImage`
   - `struct NfoNamingPolicy final`:
     - `std::vector<MovieNfoFilename> movieFilenames{MovieNfoFilename::FilenameNfo};` (capped at `kMaxFilenames = 4U`)
     - `DiscNfoPlacement discPlacement{DiscNfoPlacement::DiscSubfolder};`
     - `bool skipGenericForMultiMovieDir{true};`

2. **Zero-Heap `noexcept` Fast-Path Helpers (CERT ERR55-CPP):**
   - `[[nodiscard]] static DiscLayoutKind detectDiscLayout(std::string_view relPath) noexcept;`
     - Scans POSIX `/` (and `\` normalized) segments case-insensitively for `VIDEO_TS` -> `DvdVideoTs`, `BDMV` -> `BluRayBdmv`, or `.iso`/`.img` extension -> `IsoImage`; otherwise `None`.
   - `[[nodiscard]] static std::string_view filenameSlug(MovieNfoFilename kind) noexcept;`
   - `[[nodiscard]] static bool parseFilenameSlug(std::string_view text, MovieNfoFilename& out) noexcept;`
   - `[[nodiscard]] static std::string_view placementSlug(DiscNfoPlacement p) noexcept;`
   - `[[nodiscard]] static bool parsePlacement(std::string_view text, DiscNfoPlacement& out) noexcept;`

3. **Path Resolution & Precedence APIs:**
   - `[[nodiscard]] static std::vector<std::string> resolveMoviePaths(const Movie& movie, const NfoNamingPolicy& policy, bool isMultiMovieDir = false);`
     - Locates the primary video/disc file (`MediaFileKind::Video`, falling back to `movie.files.front()`).
     - Computes `movieRootDir` (parent of `VIDEO_TS`/`BDMV` for disc layouts, or parent directory of the primary file).
     - Computes clean stem via `FileClassifier::stemOf()` with optional stacking-suffix strip (`CD1`/`Part1`/`Disc1`).
     - Resolves each configured `MovieNfoFilename`, validates every path with `RelativePath::create()` (rejects `..` / NUL bytes), and deduplicates case-insensitively.
     - Enforces the multi-movie directory guard: if `isMultiMovieDir && policy.skipGenericForMultiMovieDir`, omits `movie.nfo` and `<folder>.nfo` and ensures `<stem>.nfo` is emitted if the result would otherwise be empty.
   - `[[nodiscard]] static std::string selectPrimaryNfo(const std::vector<std::string>& nfoRelPaths, const Movie& movie, const NfoNamingPolicy& policy);`
     - Ranks candidate NFO files in a movie group:
       1. Exact match against `resolveMoviePaths(movie, policy)` in configured priority order.
       2. Disc-standard NFO (`VIDEO_TS/VIDEO_TS.nfo`, `BDMV/index.nfo`).
       3. `<stem>.nfo`, then `movie.nfo`, then `<folder>.nfo`, then first remaining `.nfo`.

### 3.2 Tier 1 — `MoviesConfig` (`libs/MediaCore/ModuleConfigs.{h,cpp}`)

- Keep existing `std::string nfoFilename{"<stem>.nfo"};` intact for backward compatibility.
- Add additive fields:
  - `std::vector<std::string> nfoFilenames{"<stem>.nfo"};`
  - `std::string discNfoPlacement{"disc-subfolder"};`
  - `bool skipGenericNfoMultiMovie{true};`
- Add `[[nodiscard]] NfoNamingPolicy toNfoNamingPolicy() const;` (falls back to `nfoFilename` when `nfoFilenames` is empty).
- Update `MoviesConfig::toJson()` and `MoviesConfig::fromJson()` to serialize and parse all three fields cleanly.

### 3.3 Tier 1 — `BatchMediaRunner` & `MediaLibraryIndexer`

- **`libs/MediaCore/BatchMediaRunner.{h,cpp}`:**
  - Extend `writeMovieNfos()` with an optional trailing parameter `const NfoNamingPolicy& namingPolicy = {}` (100% backward compatible for existing callers).
  - Pre-scan `movies` to compute a `std::map<std::string, std::size_t>` of movie root directories to detect `isMultiMovieDir` (`count > 1`).
  - Resolve all target NFO paths via `NfoNamingPolicy::resolveMoviePaths(movie, namingPolicy, isMultiMovieDir)` and write each target atomically (`fs.createDirs(parent)` + `fs.writeAtomic()`).
- **`libs/MediaCore/MediaLibraryIndexer.cpp`:**
  - When indexing disc folders (`VIDEO_TS/`, `BDMV/`), ensure `VIDEO_TS/VIDEO_TS.nfo` and `BDMV/index.nfo` (as well as root `movie.nfo`, `VIDEO_TS.nfo`, `index.nfo`) are attached to the disc `Movie::files` as `MediaFileKind::Nfo`.
  - When `settings.parseNfoOnScan` is enabled and multiple NFOs exist in a movie's `files`, use `NfoNamingPolicy::selectPrimaryNfo()` to pick the authoritative NFO.

### 3.4 Tier 2 — `FileManagerController` (`libs/FileManagerQt/FileManagerController.{h,cpp}`)

- Add `[[nodiscard]] Q_INVOKABLE QStringList previewNfoPaths(int movieRow) const;` returning the resolved relative NFO destination path(s) for `movieRow` using `moviesConfig().toNfoNamingPolicy()`.
- Update `writeMovieNfo(int movieRow, tfm::media::NfoDialect dialect)` to resolve all configured targets via `NfoNamingPolicy::resolveMoviePaths()` (respecting multi-movie directory detection across `movieModel_.movies()`) and write each target atomically.
- Update `startBatchJob(BatchJobKind::WriteNfo)` to pass `moviesConfig().toNfoNamingPolicy()` to `BatchMediaRunner::writeMovieNfos()`.

### 3.5 Tier 3 — `tfm-gui`, `tfm-cli`, and `tfm-tui`

- **`apps/gui-qt/ScanSettingsDialog.{h,cpp}`:**
  - Add NFO naming controls on the Media Grouping tab:
    - Checkboxes: `<stem>.nfo`, `movie.nfo`, `Disc NFO (VIDEO_TS.nfo / index.nfo)`, `<folder>.nfo` (guaranteeing at least one remains checked or defaulting to `<stem>.nfo`).
    - Combo box: `Disc NFO Placement` (`Inside VIDEO_TS / BDMV`, `Movie Root Folder`).
    - Checkbox: `Skip generic movie.nfo in multi-movie folders`.
  - Load from / persist to `controller_.moviesConfig()` via `updateMoviesConfig()`.
- **`apps/gui-qt/NfoToolsDialog.{h,cpp}`:**
  - Display a read-only `targetPathsLabel_` showing `controller_.previewNfoPaths(movieRow_).join(", ")` so users see the exact filename(s) and disc placement before clicking **Write NFO**.
- **`apps/cli/main.cpp`:**
  - Support optional `--nfo-names <csv>` (e.g. `<stem>.nfo,movie.nfo`) and `--disc-nfo <disc-subfolder|movie-root>` on `tfm-cli batch --action nfo` (defaulting to `movies.json` when omitted).
- **`apps/tui/TuiActions.{h,cpp}`:**
  - Pass `workspace.moduleConfigs().movies.toNfoNamingPolicy()` when writing movie NFOs in TUI.

### 3.6 Wire/File Schema Spec Sync (`docs/protocols/nfo_schema.md`)

- Add **Section 6: NFO Filenames & Disc Folder Placement** to [nfo_schema.md](protocols/nfo_schema.md) documenting `<stem>.nfo`, `movie.nfo`, `VIDEO_TS/VIDEO_TS.nfo`, `BDMV/index.nfo`, `<folder>.nfo`, `disc-subfolder` vs `movie-root`, and the multi-movie directory safety guard.

---

## 4. Verification & Edge-Case Test Plan

### 4.1 Step-by-Step Execution & Verification Gates

1. **Step 1 — Tier 1 `NfoNamingPolicy` & `MoviesConfig` (`libs/MediaCore`):**
   - Implement `NfoNamingPolicy.{h,cpp}` and update `ModuleConfigs.{h,cpp}`.
   - *Verify:* Zero-Qt `TestMediaCore` compiles with zero warnings; new `TestNfoNamingPolicy.cpp` passes.
2. **Step 2 — `BatchMediaRunner` & `MediaLibraryIndexer` integration:**
   - Wire `NfoNamingPolicy` into `BatchMediaRunner::writeMovieNfos()` and disc-folder NFO discovery/precedence in `MediaLibraryIndexer::indexMovies()`.
   - *Verify:* Existing `TestBulkEditorAndBatch`, `TestMediaLibraryIndexer`, and `TestNfoCodec` pass with zero regressions + new multi-NFO & disc-folder tests pass.
3. **Step 3 — Tier 2 `FileManagerController` & Tier 3 `tfm-gui` / `tfm-cli` / `tfm-tui`:**
   - Wire `previewNfoPaths()`, `writeMovieNfo()`, `ScanSettingsDialog`, `NfoToolsDialog`, `tfm-cli batch`, and `TuiActions`.
   - *Verify:* `TestFileManagerQt`, `TestCliApp`, and `TestTuiParity` build with zero warnings and pass.
4. **Step 4 — Schema Spec & Full Regression Gate:**
   - Update [nfo_schema.md](protocols/nfo_schema.md), [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md), and [future_features.md](future_features.md).
   - *Verify:* Full CTest suite + all 4 static compliance checks (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).

### 4.2 Edge-Case & MC/DC Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestNfoNamingPolicy.cpp` (Tier 1) | 1. `detectDiscLayout()` zero-heap `noexcept` (`ZeroHeapGuard`) on `VIDEO_TS`, `BDMV`, `.iso`, `.img`, `.mkv`, case-insensitive & backslash paths.<br>2. `resolveMoviePaths()` for single movie, stacked multi-part (`CD1`/`CD2`), DVD `VIDEO_TS` (`DiscSubfolder` vs `MovieRoot`), Blu-ray `BDMV` (`DiscSubfolder` vs `MovieRoot`), `.iso`, and `.disc` offline stub.<br>3. Multi-filename writes (`<stem>.nfo` + `movie.nfo` + `<folder>.nfo`) with deduplication (e.g. when `<stem>` == `<folder>`).<br>4. Multi-movie flat directory guard MC/DC (`isMultiMovieDir` x `skipGenericForMultiMovieDir` -> drops `movie.nfo` and falls back to `<stem>.nfo`).<br>5. Path-traversal rejection (`../evil.mkv`, NUL byte) & empty `movie.files`.<br>6. `selectPrimaryNfo()` precedence across coexisting NFO files.<br>7. `MoviesConfig` JSON round-trip for `nfoFilenames`, `discNfoPlacement`, and `skipGenericNfoMultiMovie` + legacy fallback. |
| `TestBulkEditorAndBatch.cpp` / `TestMediaLibraryIndexer.cpp` | 1. `BatchMediaRunner::writeMovieNfos()` writes both `<stem>.nfo` and `movie.nfo` atomically, places `VIDEO_TS/VIDEO_TS.nfo` and `BDMV/index.nfo`, and protects sibling movies in a flat multi-movie folder.<br>2. `MediaLibraryIndexer::indexMovies()` attaches and parses `VIDEO_TS/VIDEO_TS.nfo` and `BDMV/index.nfo`. |
| `TestFileManagerQt.cpp` & `TestCliApp.cpp` | 1. `FileManagerController::previewNfoPaths()` + `writeMovieNfo()` honor `MoviesConfig` multi-filename & disc placement.<br>2. `ScanSettingsDialog` loads/saves NFO filename checkboxes & disc placement; `NfoToolsDialog` displays resolved paths.<br>3. `tfm-cli batch --action nfo --nfo-names "<stem>.nfo,movie.nfo" --disc-nfo movie-root` writes expected files. |
