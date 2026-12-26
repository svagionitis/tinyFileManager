# Implementation Plan: Shared Movie Set Artwork Folder

> Related docs: [movie_sets_module_plan.md](movie_sets_module_plan.md) | [tmdb_collection_scraping_plan.md](tmdb_collection_scraping_plan.md) | [artwork_categories_plan.md](artwork_categories_plan.md) | [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md)

## 1. Problem Statement

Section **2.1 (Movie Sets / Collections — Shared Movie Set artwork folder)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L75) notes that while `ArtworkDownloader` ([ArtworkDownloader.h](../libs/ScraperCore/ArtworkDownloader.h)) saves per-movie/per-show artwork and `MovieSet` scraping/CRUD are implemented, there is no shared collection artwork folder resolver or convention for:

- **Kodi `movieset-artwork` folder** (`<artworkFolder>/<Set Name>/poster.jpg`, `fanart.jpg`, `clearlogo.png`, etc.).
- **Emby / Jellyfin convention** (same per-set subfolder or flat `<artworkFolder>/<Set Name>-<kind>.<ext>`).
- **Optional TMDb ID folder naming** (`<Set Name> {tmdb-<id>}` or `<Set Name> [tmdbid=<id>]` for collision-free matching).

---

## 2. Target Architecture

### ASCII Diagram: Movie Set Artwork Path Resolution & Save

```
+-------------------------------------------------------------------------------+
|  Tier 1 (Zero Qt) — libs/MediaCore/MovieSetArtwork.{h,cpp}                    |
|                                                                               |
|   enum class SetArtworkLayout : std::uint8_t {                                |
|     KodiSubfolder = 0U,   // <root>/<SetName>/<kind>.<ext>                    |
|     FlatPrefixed          // <root>/<SetName>-<kind>.<ext>                    |
|   }                                                                           |
|                                                                               |
|   enum class SetIdSuffix : std::uint8_t {                                     |
|     None = 0U,            // "The Matrix Collection"                          |
|     TmdbCurly,            // "The Matrix Collection {tmdb-2344}"              |
|     TmdbBracket           // "The Matrix Collection [tmdbid=2344]"            |
|   }                                                                           |
|                                                                               |
|   MovieSetArtwork::resolveFolderName(set, idSuffix)                           |
|     -> sanitizes illegal path chars & rejects traversal ("..", "/", "\\", \0) |
|   MovieSetArtwork::resolvePath(policy, set, kind, ext)                        |
|     -> relative POSIX path under policy.artworkFolder ("movieset-artwork")    |
|   MovieSetArtwork::discoverLocal(fs, policy, set)                             |
|     -> probes existing poster/fanart/banner/clearlogo/clearart/discart/thumb  |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  Tier 2/3 (Optional Follow-up)                                                |
|    - MoviesConfig fields: setArtworkFolder, setArtworkLayout, setIdSuffix     |
|    - ArtworkDownloader integration using resolvePath() + magic-byte checks    |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Path Resolution Flow

```mermaid
flowchart TD
    SET["MovieSet (name + optional TMDb ID)"] --> SAN["Sanitize Folder Name (strip illegal chars, block ..)"]
    SAN --> SUF{"SetIdSuffix"}
    SUF -->|None| NAME["Set Name"]
    SUF -->|TmdbCurly| CURLY["Set Name {tmdb-ID}"]
    SUF -->|TmdbBracket| BRACK["Set Name [tmdbid=ID]"]
    NAME & CURLY & BRACK --> LAY{"SetArtworkLayout"}
    LAY -->|KodiSubfolder| SUB["movieset-artwork/<folder>/<kind>.<ext>"]
    LAY -->|FlatPrefixed| FLAT["movieset-artwork/<folder>-<kind>.<ext>"]
    SUB & FLAT --> SAVE["Atomic Save / Local Discovery"]
```

---

## 3. Detailed Component Design

### 3.1 `MovieSetArtwork` (`libs/MediaCore/MovieSetArtwork.{h,cpp}`)

```cpp
enum class SetArtworkLayout : std::uint8_t {
    KodiSubfolder = 0U, ///< <artworkFolder>/<folder>/<kind>.<ext>
    FlatPrefixed        ///< <artworkFolder>/<folder>-<kind>.<ext>
};

enum class SetIdSuffix : std::uint8_t {
    None = 0U,     ///< "<Set Name>"
    TmdbCurly,     ///< "<Set Name> {tmdb-<id>}"
    TmdbBracket    ///< "<Set Name> [tmdbid=<id>]"
};

struct SetArtworkPolicy final {
    std::string artworkFolder{"movieset-artwork"};
    SetArtworkLayout layout{SetArtworkLayout::KodiSubfolder};
    SetIdSuffix idSuffix{SetIdSuffix::None};
};

class MovieSetArtwork final {
public:
    /// @brief Sanitize a MovieSet name into a safe single path segment (no traversal).
    [[nodiscard]] static std::string sanitizeName(std::string_view name);

    /// @brief Resolve folder or filename stem (with optional TMDb ID suffix).
    [[nodiscard]] static std::string resolveFolderName(const MovieSet& set,
                                                       SetIdSuffix idSuffix);

    /// @brief Build a validated relative POSIX path for a collection artwork asset.
    /// @return Empty string if set name, artworkFolder, or ext is invalid/unsafe.
    [[nodiscard]] static std::string resolvePath(const SetArtworkPolicy& policy,
                                                 const MovieSet& set,
                                                 ArtworkKind kind,
                                                 std::string_view ext);

    /// @brief Discover existing local collection artwork files under rootDir.
    [[nodiscard]] static std::vector<ArtworkRef> discoverLocal(
        const tfm::file::IFileSystem& fs,
        std::string_view rootDir,
        const SetArtworkPolicy& policy,
        const MovieSet& set);
};
```

- **Path safety:**
  - `sanitizeName()` replaces `< > : " / \ | ? *` and ASCII control bytes (`< 0x20`) with `_`, trims trailing spaces/dots (Windows safety), and rejects `.` / `..` / empty names.
  - `resolvePath()` validates `policy.artworkFolder` has no `..` segment or NUL byte, lowercases `ext` via `AsciiUtils::toLowerAscii` (`CERT STR37-C`), and restricts `ext` to `jpg`, `jpeg`, `png`, `webp`.
  - Uses canonical slugs matching `ArtworkDownloader::kindSlug()`: `poster`, `fanart`, `banner`, `clearlogo`, `clearart`, `discart`, `thumb`, `keyart`.
- **TMDb ID lookup:** Searches `set.externalIds` for `ExternalProvider::Tmdb` with non-empty ASCII-digit ID (prevents path injection via crafted ID strings). If absent, omits the suffix gracefully.
- **`discoverLocal()`:** Probes the standard collection kinds (`Poster`, `Fanart`, `Banner`, `ClearLogo`, `ClearArt`, `DiscArt`, `Thumb`, `KeyArt`) across `jpg`, `png`, `webp` using `fs.exists()`.

### 3.2 `MoviesConfig` Persistence & `ArtworkDownloader` Wiring

#### `MoviesConfig` (`libs/MediaCore/ModuleConfigs.{h,cpp}`)

Add three backward-compatible fields with defaults matching `SetArtworkPolicy` (mirroring `toNfoNamingPolicy()`):

```cpp
std::string setArtworkFolder{"movieset-artwork"};
std::string setArtworkLayout{"kodi-subfolder"}; // "kodi-subfolder" | "flat-prefixed"
std::string setArtworkIdSuffix{"none"};         // "none" | "tmdb-curly" | "tmdb-bracket"

/// @brief Build a SetArtworkPolicy from configured collection artwork fields.
[[nodiscard]] SetArtworkPolicy toSetArtworkPolicy() const;
```

- **JSON serialization (`MoviesConfig::toJson()` / `fromJson()`):**
  - Emit keys `"setArtworkFolder"`, `"setArtworkLayout"`, `"setArtworkIdSuffix"`.
  - On load, absent keys keep compile-time defaults (backward compatible with existing `movies.json` files).
  - Unrecognized layout/suffix slugs fall back safely to `KodiSubfolder` / `None`.
- **`toSetArtworkPolicy()`:** Maps slugs case-insensitively via `AsciiUtils::equalsIgnoreCase` (`CERT STR37-C`).

#### `ArtworkDownloader` (`libs/ScraperCore/ArtworkDownloader.{h,cpp}`)

Add a small helper reusing `MovieSetArtwork::resolvePath()`, `isSafeHttpUrl()`, `sniffImageExt()`, and `fs.writeAtomic()`:

```cpp
/// @brief Download a single MovieSet artwork asset into the shared movieset-artwork folder.
[[nodiscard]] static ArtworkError downloadSetArtwork(
    IHttpClient& http,
    tfm::file::IFileSystem& fs,
    std::string_view rootDir,
    const tfm::media::SetArtworkPolicy& policy,
    const tfm::media::MovieSet& set,
    const ArtworkCandidate& candidate,
    SubtitleCollisionPolicy collision = SubtitleCollisionPolicy::SkipExisting);
```

- Validates `candidate.url` via `isSafeHttpUrl()`, enforces `kMaxArtworkBytes`, sniffs real image extension via `sniffImageExt()`, resolves relative destination via `MovieSetArtwork::resolvePath()`, respects `collision`, and writes atomically via `fs.writeAtomic()`.

---

## 4. Safety & Compliance Invariants

- **Zero Qt in Tier 1 (`MediaCore`).**
- **Path traversal rejection:** Rejects `..`, leading `/`, `\`, NUL bytes, and non-digit TMDb IDs in folder suffixes.
- **Windows filename safety:** Strips reserved chars and trailing dots/spaces.
- **STR37-C (`AsciiUtils`), strict `<cstdint>`/`<cstddef>` IWYU, `{}` on all `if`, function names `< 30` chars.**

---

## 5. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | *(Done)* Add `libs/MediaCore/MovieSetArtwork.{h,cpp}` and register in `libs/MediaCore/CMakeLists.txt` | `MediaCore` compiles cleanly with 0 warnings |
| **2** | *(Done)* Add unit & edge-case tests in `tests/MediaCoreTests/TestMovieSets.cpp` | Subfolder/flat layouts, TMDb suffix modes, sanitization, traversal rejection, crafted ID rejection, and `discoverLocal()` pass |
| **3** | Add `setArtworkFolder`, `setArtworkLayout`, `setArtworkIdSuffix`, and `toSetArtworkPolicy()` in `libs/MediaCore/ModuleConfigs.{h,cpp}` | `TestModuleConfigs` JSON round-trip + legacy fallback tests pass |
| **4** | Add `ArtworkDownloader::downloadSetArtwork()` in `libs/ScraperCore/ArtworkDownloader.{h,cpp}` | `TestArtworkDownloader` atomic save, magic-byte check, collision, and traversal rejection tests pass |
| **5** | Update [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L75) and run `verify_relative_paths.py --strict` | All checks pass |

---

## 6. Edge-Case & Fault-Injection Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `TestMovieSets.cpp` | *(Done)* 1. `KodiSubfolder` and `FlatPrefixed` produce expected POSIX paths.<br>2. `TmdbCurly` (`{tmdb-2344}`) and `TmdbBracket` (`[tmdbid=2344]`) append suffix only when valid numeric TMDb ID exists.<br>3. Crafted TMDb ID (`"../evil"`) omits suffix safely.<br>4. Illegal chars (`: / \ ? * < > " |`), trailing dots/spaces, and `..` are sanitized or rejected.<br>5. Unsafe `artworkFolder` (`"../out"`, `"\0"`) and invalid `ext` (`"exe"`) return empty string.<br>6. `discoverLocal()` finds existing `poster.jpg`/`fanart.png` via `MockFileSystem`. |
| `TestModuleConfigs.cpp` | 1. `MoviesConfig` JSON round-trips `setArtworkFolder`/`setArtworkLayout`/`setArtworkIdSuffix`.<br>2. Absent keys and unknown slugs fall back safely to defaults.<br>3. `toSetArtworkPolicy()` maps all layout/suffix slugs case-insensitively. |
| `TestArtworkDownloader.cpp` | 1. `downloadSetArtwork()` saves valid PNG/JPEG atomically to resolved `movieset-artwork` path.<br>2. Rejects invalid URL, non-image payload, and unsafe `artworkFolder`.<br>3. Respects `SkipExisting` collision policy. |
