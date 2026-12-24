# Implementation Plan: Config-to-Engine Token Alignment

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [empty_dir_cleanup_and_presets_plan.md](empty_dir_cleanup_and_presets_plan.md) | [rich_entity_fields_plan.md](rich_entity_fields_plan.md)

## 1. Problem Statement

Section **2.5 (Renamer Engine & Template System — Config-to-Engine Token Alignment)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) flags a concrete mismatch between default renamer templates in [ModuleConfigs.h](../libs/MediaCore/ModuleConfigs.h) and supported tokens in [RenamerEngine.cpp](../libs/FileCore/RenamerEngine.cpp#L169-L204):

| Config Struct | Default Pattern | Unsupported Token(s) Today |
| :--- | :--- | :--- |
| `TvShowsConfig` | `${showTitle} (${year})` | `${showTitle}` |
| `TvShowsConfig` | `Season ${season02}` | `${season02}` (engine only accepts `${season:02}`) |
| `TvShowsConfig` | `${showTitle} - S${season02}E${episode02} - ${episodeTitle}` | `${showTitle}`, `${season02}`, `${episode02}`, `${episodeTitle}` |
| `MusicConfig` | `${artist}` | `${artist}` |
| `MusicConfig` | `${album} (${year})` | `${album}` |
| `MusicConfig` | `${track02} - ${title}` | `${track02}` |

Passing any default `TvShowsConfig` or `MusicConfig` pattern directly into `RenamerEngine::renderTemplate()` currently fails with `RenameError::InvalidTemplate`.

---

## 2. Target Architecture

### ASCII Diagram: Unified Token Table

```
+-------------------------------------------------------------------------------+
|               RenamerMetadata & renderTemplate() TOKEN ALIGNMENT              |
|                                                                               |
|  [Existing Tokens — Preserved 100%]                                           |
|    ${title}, ${year}, ${season}, ${season:02}, ${episode}, ${episode:02},     |
|    ${resolution}, ${codec}, ${hdr}, ${bitdepth}, ${audiocodec},               |
|    ${audiochannels}, ${audiolangs}, ${sublangs}, ${ext}                       |
|                                                                               |
|  [New Config-Aligned Tokens & Fields]                                         |
|    TV Shows:  ${showTitle}, ${season02} (alias of ${season:02}),              |
|               ${episode02} (alias of ${episode:02}), ${episodeTitle}          |
|    Music:     ${artist}, ${album}, ${track}, ${track:02}, ${track02},         |
|               ${disc}, ${disc:02}                                             |
|                                                                               |
|  [Result]                                                                     |
|    Every default pattern in MoviesConfig, TvShowsConfig, and MusicConfig      |
|    renders cleanly via RenamerEngine::renderTemplate() with zero breaking     |
|    changes to existing templates.                                             |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Token Resolution Flow

```mermaid
flowchart TD
    CFG["ModuleConfigs Defaults<br/>(MoviesConfig / TvShowsConfig / MusicConfig)"] --> ENG["RenamerEngine::renderTemplate()"]
    LEGACY["Existing Templates<br/>(${title}, ${season:02}, ${episode:02}, ...)"] --> ENG
    ENG --> TV["TV: showTitle, season02, episode02, episodeTitle"]
    ENG --> MUS["Music: artist, album, track, track:02, track02, disc, disc:02"]
    ENG --> FALLBACK["Unknown Token -> RenameError::InvalidTemplate"]
```

---

## 3. Detailed Component Design

### 3.1 Extend `RenameMetadata` (`libs/FileCore/RenamerEngine.h`)

Append new optional fields at the end of `RenameMetadata` with default `{}` / `0U` initializers (100% backward-compatible for existing callers):

```cpp
std::string showTitle{};     ///< TV series title (falls back to title if empty).
std::string episodeTitle{};  ///< TV episode title.
std::string artist{};        ///< Performing artist name (music).
std::string album{};         ///< Album title (music).
std::uint16_t track{0U};     ///< Track number (music, 0 if unset).
std::uint16_t disc{0U};      ///< Disc number (music, 0 if unset).
```

### 3.2 Update `RenamerEngine::renderTemplate()` (`libs/FileCore/RenamerEngine.cpp`)

Add handling for the new tokens inside the existing zero-regex parser loop:

| Token | Output |
| :--- | :--- |
| `showTitle` | `meta.showTitle.empty() ? meta.title : meta.showTitle` |
| `season02` | `formatZeroPadded(meta.season, 2U)` (alias of `season:02`) |
| `episode02` | `formatZeroPadded(meta.episode, 2U)` (alias of `episode:02`) |
| `episodeTitle` | `meta.episodeTitle` |
| `artist` | `meta.artist` |
| `album` | `meta.album` |
| `track` | `std::to_string(meta.track)` |
| `track:02` / `track02` | `formatZeroPadded(meta.track, 2U)` |
| `disc` | `std::to_string(meta.disc)` |
| `disc:02` | `formatZeroPadded(meta.disc, 2U)` |

- **No changes needed to `ModuleConfigs.h` defaults:** every existing default JSON pattern (`${showTitle}`, `${season02}`, `${episode02}`, `${episodeTitle}`, `${artist}`, `${album}`, `${track02}`) works immediately without breaking any saved config files.
- **No `std::regex`:** stays flat, bounded (`kMaxTokenCount = 64U`), and deterministic.

---

## 4. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Extend `RenameMetadata` in [RenamerEngine.h](../libs/FileCore/RenamerEngine.h) and add token branches in [RenamerEngine.cpp](../libs/FileCore/RenamerEngine.cpp) | `TestFileCore` compiles with 0 warnings |
| **2** | Add alignment & edge-case tests in [TestRenamerEngine.cpp](../tests/FileCoreTests/TestRenamerEngine.cpp) and [TestModuleConfigs.cpp](../tests/MediaCoreTests/TestModuleConfigs.cpp) | All default `MoviesConfig`/`TvShowsConfig`/`MusicConfig` patterns render with `RenameError::Ok` |
| **3** | Run full CTest regression suite, all 4 static compliance checks, and mark row *Implemented* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | Full CTest + compliance scripts pass |

---

## 5. Edge-Case & Characterization Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `tests/FileCoreTests/TestRenamerEngine.cpp` (`SupportsConfigAlignedTvAndMusicTokens`) | 1. TV tokens: `${showTitle} - S${season02}E${episode02} - ${episodeTitle}` renders cleanly.<br>2. `showTitle` fallback: when `meta.showTitle` is empty, `${showTitle}` falls back to `meta.title`.<br>3. Music tokens: `${artist}/${album} (${year})/${track02} - ${title}` and `${disc:02}-${track:02}` render cleanly.<br>4. Zero-padding boundaries: `track = 0` -> `"00"`, `track = 7` -> `"07"`, `track = 12` -> `"12"`.<br>5. Unknown token (`${bogus}`) still returns `RenameError::InvalidTemplate`. |
| `tests/MediaCoreTests/TestModuleConfigs.cpp` | Renders every default pattern from `MoviesConfig`, `TvShowsConfig`, and `MusicConfig` through `RenamerEngine::renderTemplate()` asserting `RenameError::Ok`. |
