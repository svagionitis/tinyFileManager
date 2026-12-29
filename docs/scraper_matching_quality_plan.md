# Implementation Plan: Matching & Media Quality (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) | Related: [scraper_settings_plan.md](scraper_settings_plan.md) | [scraper_resiliency_plan.md](scraper_resiliency_plan.md) | [scraper_security_hardening_plan.md](scraper_security_hardening_plan.md) | [scraper_diagnostics_provenance_plan.md](scraper_diagnostics_provenance_plan.md)

Focused implementation plan for **Section 2.5 ("Matching & Media Quality")** of [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md):

1. **Subtitle encoding normalization** (`SubtitleEncoding.{h,cpp}` + `SubtitleDownloader::saveSidecar()`).
2. **Smart ranking** for subtitles (release-group, codec, source, FPS alignment) and artwork (resolution + aspect-ratio thresholds).
3. **User alias / ID pin cache** (`MatchPinStore.{h,cpp}` + optional hook in `ScrapeMatchSession::search()`).

All changes stay pure C++17 in Tier 1 (`libs/ScraperCore`), with zero Qt dependencies, zero `std::regex`, explicit `<cstdint>` / `<cstddef>` + `std::` qualification, and bounded input/allocation sizes.

---

## 1. Current State & Exact Gap

| Component | Current Capability | Gap |
| :--- | :--- | :--- |
| [SubtitleDownloader.h](../libs/ScraperCore/SubtitleDownloader.h) | `parseQueryFromPath()`, `rankCandidates(subs)`, `buildSidecarPath()`, `saveSidecar()` (expects UTF-8, `<= 4 MiB`, 0 NUL bytes), `extractSubtitlePayload()` (stored-ZIP) | Legacy 8-bit subtitles (Windows-1253 Greek, Windows-1252 Western, ISO-8859-1) and UTF-16 BOM payloads fail validation or save mojibake instead of converting to clean UTF-8. |
| [SubtitleDownloader.h](../libs/ScraperCore/SubtitleDownloader.h) (`rankCandidates`) | Deterministic sort: `hashMatched > !aiTranslated > trustedUploader > downloadCount > rating` | Ignores release-group/codec/source token overlap with the video filename and ignores FPS alignment (`SubtitleResult::fps` vs video FPS). |
| [ArtworkDownloader.h](../libs/ScraperCore/ArtworkDownloader.h) (`rankArtwork`) | Deterministic sort: preferred language -> textless -> resolution -> likes (`ArtworkCandidate` already carries `width`, `height`, `language`, `likes`, `voteAverage`) | No resolution floor or aspect-ratio filter/ranking policy to reject tiny thumbnails or mismatched poster/fanart aspect ratios. |
| [ScrapeMatchSession.h](../libs/ScraperCore/ScrapeMatchSession.h) | `listProviders()`, `search()`, `fetchMovie()`, `fetchTvShow()`, `fetchSong()` (capped at `kMaxSearchResults = 50U`) | No persistent store of manual match rejections or pinned external IDs; repeated scans re-surface rejected candidates and ambiguous searches. |

---

## 2. Target Architecture

### ASCII Diagram: Section 2.5 Components

```
+-------------------------------------------------------------------------------+
|                    SECTION 2.5 MATCHING & MEDIA QUALITY                       |
|                                                                               |
|  [Part A: Subtitle Encoding Normalization]                                    |
|    raw bytes (<= 4 MiB)                                                       |
|         |                                                                     |
|         v                                                                     |
|    detectSubtitleEncoding()  [zero-heap, noexcept]                            |
|      • UTF-8 BOM (EF BB BF)         -> strip BOM, validate UTF-8              |
|      • UTF-16 LE / BE BOM           -> decode surrogates -> UTF-8             |
|      • Valid UTF-8 (no BOM)         -> pass through unchanged                 |
|      • Legacy 8-bit (hint or auto)  -> Windows-1253 / Windows-1252 / Latin-1  |
|         |                                                                     |
|         v                                                                     |
|    normalizeToUtf8(raw, hint, outUtf8) -> clean UTF-8, LF endings, 0 NULs     |
|                                                                               |
|  [Part B: Smart Ranking]                                                      |
|    Subtitles: SubtitleMatchContext { releaseName, videoFps }                  |
|      • Existing precedence kept: hashMatch > !ai > trusted                    |
|      • New tie-break score: releaseGroup + codec + source + fps alignment     |
|      • Legacy rankCandidates(subs) unchanged (calls overload with empty ctx)  |
|                                                                               |
|    Artwork: ArtworkQualityPolicy { minWidth, minHeight, minAspect, maxAspect, |
|                                    preferTextless, preferredLanguages }       |
|      • filterArtwork(candidates, policy) -> drops out-of-bounds dimensions    |
|      • rankArtwork(candidates, policy)   -> lang + textless + aspect + res    |
|                                                                               |
|  [Part C: User Alias / ID Pin Cache]                                          |
|    MatchPinStore (atomic JSON: <dir>/match_pins.json via IFileSystem+JsonLite)|
|      • Key: (mediaKind, normalizedTitle, optional year)                       |
|      • pinned: ExternalId { provider, id }                                    |
|      • rejected: set of "<provider>:<id>"                                     |
|      • ScrapeMatchSession::search(..., const MatchPinStore* pins = nullptr)   |
|        -> pins sorted first with score 1.0; rejected candidates filtered out  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Data & Control Flow

```mermaid
flowchart TD
    subgraph Enc["Part A: SubtitleEncoding"]
        E1["Raw bytes (<= 4 MiB)"] --> E2{"BOM or valid UTF-8?"}
        E2 -->|UTF-8 BOM / valid| E3["Strip BOM + normalize CRLF -> LF"]
        E2 -->|UTF-16 LE/BE BOM| E4["Decode UTF-16 + surrogates -> UTF-8"]
        E2 -->|Invalid UTF-8 bytes| E5["Apply hint or Windows-1252/1253/Latin-1 table"]
        E3 & E4 & E5 --> E6["Clean UTF-8 (0 NUL bytes) -> saveSidecar()"]
    end

    subgraph Rank["Part B: Smart Ranking"]
        R1["SubtitleResult[] + SubtitleMatchContext"] --> R2["scoreSubtitleMatch()<br/>group + codec + source + FPS"]
        R2 --> R3["Deterministic sort<br/>hash > human > trusted > score > dl"]
        A1["ArtworkCandidate[] + ArtworkQualityPolicy"] --> A2["filterArtwork()<br/>minW/H + aspect bounds"]
        A2 --> A3["rankArtwork()<br/>lang + textless + aspect + res + likes"]
    end

    subgraph Pins["Part C: MatchPinStore"]
        P1["ScrapeMatchSession::search(provider, query, out, pins)"] --> P2{"pins != nullptr?"}
        P2 -->|No| P3["Standard fan-out & rank"]
        P2 -->|Yes| P4["Filter rejected provider:id<br/>Promote pinned ExternalId first"]
        P4 --> P5["Persist updates atomically via match_pins.json"]
    end
```

---

## 3. Detailed Design

### 3.1 Part A: Subtitle Encoding Normalization (`libs/ScraperCore/SubtitleEncoding.{h,cpp}`)

Zero external dependencies (no ICU, no `iconv`), pure C++17, zero `std::regex`.

```cpp
enum class SubtitleEncoding : std::uint8_t {
    Auto = 0U,      ///< Detect BOM, valid UTF-8, else heuristic/fallback.
    Utf8,           ///< UTF-8 (strips optional BOM).
    Utf16Le,        ///< UTF-16 little-endian.
    Utf16Be,        ///< UTF-16 big-endian.
    Windows1253,    ///< Greek legacy codepage (CP1253).
    Windows1252,    ///< Western European legacy codepage (CP1252).
    Iso88591        ///< Latin-1 byte-to-codepoint identity mapping.
};

struct EncodingConvertResult final {
    bool ok{false};
    SubtitleEncoding detected{SubtitleEncoding::Utf8};
    bool converted{false};  ///< True if bytes changed (BOM stripped or transcoded).
    std::string text{};     ///< Clean UTF-8 payload (zero NUL bytes).
};
```

**Core API:**
- `[[nodiscard]] bool isValidUtf8(std::string_view bytes) noexcept;` — strict RFC 3629 byte-state validator (rejects overlong encodings, UTF-16 surrogates `U+D800..U+DFFF`, codepoints `> U+10FFFF`, and truncated sequences). Zero-heap, `noexcept`.
- `[[nodiscard]] SubtitleEncoding detectSubtitleEncoding(std::string_view bytes, SubtitleEncoding fallback = SubtitleEncoding::Windows1252) noexcept;` — checks UTF-8 BOM (`EF BB BF`), UTF-16 LE BOM (`FF FE`), UTF-16 BE BOM (`FE FF`), valid UTF-8 scan, otherwise returns `fallback` (or `Windows1253` when Greek-range heuristic triggers and `fallback == Auto`). Zero-heap, `noexcept`.
- `[[nodiscard]] EncodingConvertResult normalizeSubtitleUtf8(std::string_view rawBytes, SubtitleEncoding hint = SubtitleEncoding::Auto, SubtitleEncoding fallback = SubtitleEncoding::Windows1252);`
  - Enforces `rawBytes.size() <= SubtitleDownloader::kMaxPayloadBytes` (4 MiB).
  - Transcodes via static `constexpr std::array<std::uint16_t, 128>` tables for `Windows1253` and `Windows1252`; direct `0x00..0xFF` codepoint mapping for `Iso88591`.
  - Rejects embedded NUL bytes (`0x00`) in 8-bit/UTF-8 paths and unpaired surrogates in UTF-16 paths (replaces with `U+FFFD` only when `allowReplacement` is not needed, or returns `ok = false` on truncated/invalid input — **decision: return `ok = false` on embedded NUL in UTF-8/8-bit, replace invalid lone UTF-16 surrogates with `U+FFFD`? Keep deterministic: reject embedded NULs in all decoded output**).
  - Normalizes `\r\n` and lone `\r` to `\n`.

**Integration with `SubtitleDownloader`:**
- Add additive overload `saveSidecar(..., bool normalizeEncoding, std::string& outSavedPath, SubtitleEncoding hint = SubtitleEncoding::Auto)` (or an explicit `EncodingPolicy` enum: `enum class EncodingPolicy : std::uint8_t { RequireUtf8 = 0U, NormalizeToUtf8 };` to follow the repo rule of using enums instead of booleans for parameters).
- Existing `saveSidecar()` signature stays unchanged and preserves current strict behavior.
- In `extractSubtitlePayload()`, optional overload accepts `EncodingPolicy` so callers downloading ZIP-wrapped legacy `.srt` files normalize cleanly before saving.

**Windows-1253 auto-detection heuristic (when `hint == Auto` and `fallback == Auto`):**
- Only runs after BOM and valid UTF-8 checks fail.
- Counts high-byte frequency (`0xC1..0xFE` Greek uppercase/lowercase vs `0xE0..0xFF` Western accented patterns).
- Also accepts an explicit language hint (`LanguageCode` `"el"` -> `Windows1253`, else `Windows1252`) via helper `defaultFallbackForLang(LanguageCode lang) noexcept`.

---

### 3.2 Part B: Smart Ranking (`SubtitleDownloader` & `ArtworkDownloader`)

#### Subtitle Smart Ranking

```cpp
struct SubtitleMatchContext final {
    std::string_view videoFileName{}; ///< Original video stem/filename for token extraction.
    float videoFps{0.0F};             ///< Video frame rate (0.0F = unknown).
    static constexpr float kFpsTolerance{0.05F};
};

struct SubtitleMatchScore final {
    std::int32_t total{0};
    bool releaseGroupMatch{false};
    bool codecMatch{false};
    bool sourceMatch{false};
    bool fpsAligned{false};
    bool fpsMismatch{false};
};
```

**Deterministic token extraction (zero-heap, zero-regex, ASCII-only):**
- Lowercase ASCII scan splitting on `.`, `_`, `-`, ` `, `[`, `]`, `(`, `)`.
- **Codec tokens:** `x264`, `h264`, `avc`, `x265`, `h265`, `hevc`, `av1`, `xvid`, `divx`, `vp9`.
- **Source tokens:** `bluray`, `bdrip`, `brrip`, `remux`, `web-dl`, `webdl`, `webrip`, `hdtv`, `dvdrip`, `hdrip`.
- **Release-group token:** trailing alphanumeric token after the last `-` (before extension), length `2..20`, excluding codec/source/resolution tokens (`720p`, `1080p`, `2160p`, `4k`, `10bit`, `hdr`).
- **Scoring weights (additive tie-breaker inside equal `(hashMatched, !aiTranslated, trustedUploader)` bucket):**
  - Release-group match: `+40`
  - Source match: `+20`
  - Codec match: `+15`
  - FPS alignment:
    - Both `videoFps > 0` and `sub.fps > 0`:
      - `std::fabs(sub.fps - videoFps) <= 0.05F`: `+25` (`fpsAligned = true`)
      - Otherwise: `-30` (`fpsMismatch = true`)
- **APIs (additive, existing signatures preserved):**
  - `[[nodiscard]] static SubtitleMatchScore scoreCandidate(const SubtitleResult& sub, const SubtitleMatchContext& ctx) noexcept;`
  - `static void rankCandidates(std::vector<SubtitleResult>& subs, const SubtitleMatchContext& ctx);`
  - Existing `rankCandidates(std::vector<SubtitleResult>& subs)` delegates cleanly to the overload with empty context.

#### Artwork Filtering & Smart Ranking

```cpp
struct ArtworkQualityPolicy final {
    std::uint32_t minWidth{0U};             ///< Minimum pixel width (0 = no floor; unknown passes when 0).
    std::uint32_t minHeight{0U};            ///< Minimum pixel height (0 = no floor).
    float minAspectRatio{0.0F};             ///< Minimum width/height (0.0 = disabled).
    float maxAspectRatio{0.0F};             ///< Maximum width/height (0.0 = disabled).
    float targetAspectRatio{0.0F};          ///< Preferred aspect ratio for ranking (0.0 = kind default).
    bool rejectUnknownDimensions{false};    ///< Drop width==0 or height==0 when floor/ratio is active.
    bool preferTextless{true};              ///< Prefer language == "" for fanart/backgrounds.
};
```

**Default aspect ratio targets by `ArtworkKind` (helper `defaultAspectTarget(ArtworkKind) noexcept`):**
- `Poster`, `KeyArt`, `SeasonPoster`: `0.667F` (`2:3`)
- `Fanart`, `ExtraFanart`, `Thumb`, `ExtraThumbs`, `SeasonFanart`, `SeasonThumb`: `1.778F` (`16:9`)
- `Banner`, `SeasonBanner`: `5.405F` (`758x140`)
- `DiscArt`, `AlbumCover`: `1.0F` (`1:1`)
- Others (`ClearLogo`, `ClearArt`, `CharacterArt`): `0.0F` (aspect-neutral)

**APIs (additive, existing `rankArtwork(candidates, preferredLang)` preserved):**
- `[[nodiscard]] static bool meetsQuality(const ArtworkCandidate& c, const ArtworkQualityPolicy& policy) noexcept;`
- `static void filterArtwork(std::vector<ArtworkCandidate>& candidates, const ArtworkQualityPolicy& policy);`
- `static void rankArtwork(std::vector<ArtworkCandidate>& candidates, LanguageCode preferredLang, const ArtworkQualityPolicy& policy);`
  - Sort precedence:
    1. Preferred language exact match (or textless when `preferTextless` and candidate has empty `language` for non-poster kinds).
    2. Aspect-ratio closeness bucket (when `targetAspectRatio > 0.0F` and dimensions are known): `|ratio - target| / target <= 0.10F` ahead of larger drift.
    3. Pixel area (`static_cast<std::uint64_t>(width) * height`, descending).
    4. Likes count (descending), then `voteAverage` (descending), then deterministic URL tie-break.

---

### 3.3 Part C: User Alias / ID Pin Cache (`libs/ScraperCore/MatchPinStore.{h,cpp}`)

Persists user-curated match pins and candidate rejections atomically in `<dataDir>/match_pins.json` via `IFileSystem` + `JsonLite`.

**Limits & safety invariants:**
- `static constexpr std::size_t kMaxFileBytes{256U * 1024U};` (256 KiB cap)
- `static constexpr std::size_t kMaxEntries{2048U};` (bounded map size)
- `static constexpr std::size_t kMaxRejectionsPerKey{64U};`
- Path validation: rejects empty path, `..` traversal, and NUL bytes.
- Atomic persistence: `fs.writeAtomic()` with schema `"version": 1`.
- Zero `std::regex`; deterministic ASCII key normalization (trim, lowercase ASCII, collapse internal spaces/punctuation).

```cpp
struct MatchPinKey final {
    ScraperMediaKind mediaKind{ScraperMediaKind::Movie};
    std::string normalizedTitle{};
    std::optional<tfm::media::ReleaseYear> year{};
};

struct MatchPinEntry final {
    std::optional<tfm::media::ExternalId> pinnedId{};
    std::string pinnedProvider{};
    std::vector<std::string> rejectedKeys{}; ///< "<provider>:<id>" entries.
    std::int64_t updatedAtMs{0};
};
```

**Core API (`MatchPinStore`):**
- `[[nodiscard]] static std::string normalizeTitle(std::string_view title);` — ASCII lowercase, trims whitespace, collapses separators (`._- `) to single space.
- `[[nodiscard]] static std::string makeKey(ScraperMediaKind kind, std::string_view title, std::optional<tfm::media::ReleaseYear> year);` — format `"<kind>:<normTitle>[:<year>]"`.
- `[[nodiscard]] static std::string makeRejectKey(std::string_view providerId, std::string_view externalId);` — format `"<provider>:<id>"`.
- `[[nodiscard]] bool load(const tfm::file::IFileSystem& fs, std::string_view filePath);`
- `[[nodiscard]] bool save(tfm::file::IFileSystem& fs, std::string_view filePath) const;`
- `bool pinMatch(const MatchPinKey& key, std::string_view providerId, const tfm::media::ExternalId& extId, std::int64_t nowMs);`
- `bool unpinMatch(const MatchPinKey& key);`
- `bool rejectCandidate(const MatchPinKey& key, std::string_view providerId, const tfm::media::ExternalId& extId, std::int64_t nowMs);`
- `void clearRejections(const MatchPinKey& key);`
- `[[nodiscard]] std::optional<tfm::media::ExternalId> lookupPin(const MatchPinKey& key, std::string* outProvider = nullptr) const;`
- `[[nodiscard]] bool isRejected(const MatchPinKey& key, std::string_view providerId, const tfm::media::ExternalId& extId) const noexcept;`

**Integration with `ScrapeMatchSession`:**
- Add additive overload or optional trailing parameter (default `nullptr` preserves all existing callers):
  ```cpp
  [[nodiscard]] ScraperError search(std::string_view providerSlug,
                                    const ScraperQuery& query,
                                    std::vector<SearchResult>& outResults,
                                    const MatchPinStore* pinStore = nullptr) const;
  ```
- When `pinStore != nullptr`:
  1. Remove any `SearchResult` where `pinStore->isRejected(key, providerSlug, candidate.externalId)`.
  2. If `pinStore->lookupPin(key)` matches a returned candidate, promote it to index `0` with `score = MatchScore::make(1.0F)`.
  3. Existing callers passing no `pinStore` see zero behavior change.

---

## 4. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Subtitle encoding module (`libs/ScraperCore/SubtitleEncoding.{h,cpp}` + CMake):**
   - Implement `isValidUtf8`, `detectSubtitleEncoding`, `defaultFallbackForLang`, `normalizeSubtitleUtf8` with static CP1253/CP1252 tables and CRLF->LF normalization.
   - Add `EncodingPolicy` overload on `SubtitleDownloader::saveSidecar()`.
   - Verify: `TestSubtitleEncoding` passes (UTF-8, BOM, UTF-16 LE/BE, CP1253 Greek, CP1252, Latin-1, malformed/NUL/oversized bounds) + `verify_iwyu_cstdint.py --strict`.

2. **Subtitle & artwork smart ranking (`SubtitleDownloader.{h,cpp}`, `ArtworkDownloader.{h,cpp}`):**
   - Add `SubtitleMatchContext`, `SubtitleMatchScore`, `scoreCandidate()`, and `rankCandidates(subs, ctx)`.
   - Add `ArtworkQualityPolicy`, `defaultAspectTarget()`, `meetsQuality()`, `filterArtwork()`, and `rankArtwork(candidates, lang, policy)`.
   - Verify: `TestSmartRanking` passes (release group/codec/source/FPS alignment + resolution/aspect filtering and tie-break determinism) + zero regressions on existing `SubtitleDownloader` and `ArtworkDownloader` tests.

3. **Match pin store & session hook (`libs/ScraperCore/MatchPinStore.{h,cpp}`, `ScrapeMatchSession.{h,cpp}`):**
   - Implement atomic JSON `MatchPinStore` with size/entry/rejection caps and traversal guards.
   - Add optional `const MatchPinStore* pinStore = nullptr` to `ScrapeMatchSession::search()`.
   - Verify: `TestMatchPinStore` passes (round-trip persistence, corrupt/oversized JSON rejection, pin promotion, rejection filtering, `nullptr` characterization).

4. **Full compliance & regression gate:**
   - Verify: full `ctest --test-dir build --output-on-failure` (100% pass, 0 warnings), `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`, and `./scripts/ci_sanitize_runner.sh` (ASan/UBSan).

---

## 5. Edge-Case & MC/DC Test Matrix

| Area | Case / Condition | Expected Result |
| :--- | :--- | :--- |
| **Encoding** | Empty payload | `ok = false` |
| **Encoding** | Payload `> 4 MiB` | `ok = false` (no oversized copy) |
| **Encoding** | UTF-8 with BOM (`EF BB BF`) | `ok = true`, `converted = true`, BOM stripped |
| **Encoding** | Overlong UTF-8 / truncated multi-byte / `> U+10FFFF` | `isValidUtf8() == false`, falls back to legacy codepage |
| **Encoding** | UTF-16 LE/BE BOM with BMP + surrogate pair | Valid UTF-8 output, `converted = true` |
| **Encoding** | UTF-16 odd trailing byte or lone surrogate | `ok = false` |
| **Encoding** | Windows-1253 Greek bytes (`0xC1..0xFE`) with `el` fallback | Clean UTF-8 Greek codepoints (`U+0391..U+03CE`) |
| **Encoding** | Windows-1252 smart quotes / Euro (`0x80`, `0x93`, `0x94`) | Clean UTF-8 (`U+20AC`, `U+201C`, `U+201D`) |
| **Encoding** | Embedded NUL (`0x00`) in 8-bit / UTF-8 input | `ok = false` |
| **Encoding** | `CRLF` and lone `CR` endings | Normalized to `\n` |
| **Encoding** | `isValidUtf8` / `detectSubtitleEncoding` zero-heap | `ZeroHeapGuard::allocCount() == 0` |
| **Subtitle Rank** | Equal `hashMatched/ai/trusted`, release-group match vs non-match | Matching group ranked first (`+40`) |
| **Subtitle Rank** | Codec (`x265`/`hevc`) + source (`bluray`/`web-dl`) match | Higher score wins tie |
| **Subtitle Rank** | FPS `23.976` vs `23.98` (diff `0.004 <= 0.05`) | `+25` bonus (`fpsAligned = true`) |
| **Subtitle Rank** | FPS `23.976` vs `25.000` (diff `> 0.05`) | `-30` penalty (`fpsMismatch = true`) |
| **Subtitle Rank** | Either `videoFps == 0` or `sub.fps == 0` | Neutral (`0`, neither aligned nor mismatch) |
| **Subtitle Rank** | `hashMatched == true` vs higher token score without hash | `hashMatched` still wins (precedence preserved) |
| **Artwork Filter** | Width/height below floor | Filtered out |
| **Artwork Filter** | `width == 0` or `height == 0` with `rejectUnknownDimensions = true/false` | MC/DC toggle verified |
| **Artwork Filter** | Aspect ratio outside `[minAspect, maxAspect]` | Filtered out |
| **Artwork Rank** | Poster `1000x1500` (2:3) vs `1920x1080` (16:9) | `2:3` poster ranked ahead of mismatched aspect |
| **MatchPinStore** | Pin + save + reload round-trip | Exact `ExternalId` + provider preserved |
| **MatchPinStore** | Reject candidate + `ScrapeMatchSession::search()` | Rejected candidate omitted from results |
| **MatchPinStore** | Pinned candidate present in search results | Promoted to index `0` with score `1.0` |
| **MatchPinStore** | Path traversal `../pins.json` or NUL byte | `load()` / `save()` return `false` |
| **MatchPinStore** | Oversized JSON (`> 256 KiB`) or invalid schema version | `load()` returns `false`, existing state untouched |
| **MatchPinStore** | `kMaxEntries` / `kMaxRejectionsPerKey` exceeded | Capped cleanly without unbounded growth |
| **MatchPinStore** | `pinStore == nullptr` | Identical output to legacy `search()` |

---

## 6. Out of Scope / Deferred

- **CLI/GUI/TUI pin management commands** (e.g. `tfm-cli scraper pin/unpin/reject`, GUI context-menu actions): wire in a follow-up once the Tier 1 `MatchPinStore` and `SubtitleEncoding` APIs land.
- **Content-based statistical encoding detection** (e.g. `uchardet`/ICU for Cyrillic/CJK/Arabic): deferred; explicit `SubtitleEncoding` hint + language fallback handles the primary Greek/Western European legacy cases without adding external dependencies.
- **Reading actual container FPS via `IMediaProbe`**: callers pass `videoFps` into `SubtitleMatchContext`; probing integration belongs in Tier 2/3 orchestration.
