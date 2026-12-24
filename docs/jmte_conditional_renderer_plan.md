# Implementation Plan: JMTE Conditional & Renderer Syntax

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [renamer_token_alignment_plan.md](renamer_token_alignment_plan.md) | [empty_dir_cleanup_and_presets_plan.md](empty_dir_cleanup_and_presets_plan.md) | [rich_entity_fields_plan.md](rich_entity_fields_plan.md)

## 1. Problem Statement

Section **2.5 (Renamer Engine & Template System — JMTE Conditional & Renderer Syntax)** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) identifies three remaining gaps compared to tinyMediaManager's JMTE template engine:

1. **Conditional blocks:** `${if token}...${end}`, `${if token}...${else}...${end}`, and negated `${if !token}...${end}` are rejected as `RenameError::InvalidTemplate`.
2. **Chained renderers:** Modifiers such as `${title;upper}`, `${title;ascii}`, `${title;dot}`, `${title;first}`, `${title;stripArticle}`, `${title;sortable}`, and `${title;lower;underscore}` are unsupported.
3. **Rich metadata tokens:** Common fields used in real-world library templates (`originalTitle`, `sortTitle`, `movieSet`, `edition`, `mediaSource`, `imdb`, `tmdb`, `certification`, `rating`) are missing from `RenameMetadata` and `RenamerEngine::renderTemplate()`.

---

## 2. Target Architecture

### ASCII Diagram: Bounded JMTE Evaluation Pipeline

```
+-------------------------------------------------------------------------------+
|               RenamerEngine::renderTemplate() (Zero-Regex)                    |
|                                                                               |
|   Template Input (<= 512 bytes)                                               |
|         |                                                                     |
|         v                                                                     |
|   [evalRange(tmpl, depth <= 8U)]                                              |
|     |-- Literal text -----------------> append to output (<= 1024 bytes)      |
|     |-- ${if [!]token} ... [${else} ...] ${end}                               |
|     |     |-- isTruthy(meta, token) -> recurse on taken branch (depth + 1)    |
|     |-- ${token[;renderer1[;renderer2...]]}                                   |
|           |-- resolveToken(meta, ext, token)                                  |
|           |-- applyRenderers(value, chain)  [RenamerRenderer.{h,cpp}]         |
|           +-- append to output (<= 1024 bytes)                                |
|                                                                               |
|   All existing flat templates (${title}, ${season:02}, ${showTitle}, ...)     |
|   pass through with identical output and zero breaking changes.               |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Parser & Renderer Flow

```mermaid
flowchart TD
    IN["Template String (<= kMaxTemplateLen)"] --> EVAL["evalRange() (depth <= kMaxIfDepth)"]
    EVAL --> LIT["Literal Segment"]
    EVAL --> COND{"${if [!]token}?"}
    COND -->|Yes| BRANCH["Match ${else} / ${end} at same nesting"]
    BRANCH --> TRUTH["Evaluate token truthiness"]
    TRUTH --> EVAL
    COND -->|No| TOK["Split token and ';' renderer chain"]
    TOK --> RES["resolveToken(meta, ext, token)"]
    RES --> REN["RenamerRenderer::applyChain()"]
    LIT --> OUT["Rendered Output (<= kMaxOutputLen)"]
    REN --> OUT
```

---

## 3. Grammar, Renderers & Rich Tokens

### 3.1 Conditional Block Syntax

| Form | Behavior |
| :--- | :--- |
| `${if token}BODY${end}` | Emits `BODY` if `token` is truthy; otherwise emits empty string. |
| `${if token}THEN${else}ELSE${end}` | Emits `THEN` if `token` is truthy; otherwise emits `ELSE`. |
| `${if !token}BODY${end}` | Negates truthiness (e.g., `${if !hdr}SDR${end}`). |

- **Truthiness rules:**
  - Numeric tokens (`year`, `season`, `episode`, `track`, `disc`, `rating`): truthy when `> 0`.
  - String tokens (all others, including `ext`): truthy when non-empty.
- **Matching rules:** Nesting depth is tracked explicitly when scanning for the matching `${else}` / `${end}` inside `evalRange()`. Unmatched `${else}`, orphan `${end}`, unclosed `${if ...}`, or nesting depth exceeding `kMaxIfDepth = 8U` returns `RenameError::InvalidTemplate`.
- **Empty output check:** A template that renders solely to empty because a conditional branch evaluated false still returns `RenameError::InvalidTemplate` (preserving existing safety invariant for `buildPlan()`).

### 3.2 Chained Renderer Syntax (`libs/FileCore/RenamerRenderer.{h,cpp}`)

Syntax: `${token;renderer1;renderer2...}` (maximum `kMaxRenderers = 8U` per token).

| Renderer | Behavior | Example |
| :--- | :--- | :--- |
| `lower` | ASCII-safe lowercase via `toLowerAscii()` | `"The Matrix"` -> `"the matrix"` |
| `upper` | ASCII-safe uppercase via `toUpperAscii()` | `"The Matrix"` -> `"THE MATRIX"` |
| `title` | ASCII word-boundary capitalization | `"the matrix"` -> `"The Matrix"` |
| `ascii` | Zero-dep UTF-8 Latin folding (`é->e`, `ü->u`, `ß->ss`, `æ->ae`, etc.) | `"Amélie"` -> `"Amelie"` |
| `dot` | Replace ASCII spaces with `.` | `"The Matrix"` -> `"The.Matrix"` |
| `underscore` | Replace ASCII spaces with `_` | `"The Matrix"` -> `"The_Matrix"` |
| `dash` | Replace ASCII spaces with `-` | `"The Matrix"` -> `"The-Matrix"` |
| `replace(a,b)` | Replace all occurrences of literal `a` with `b` (non-empty `a`) | `"A: B"` -> `"A - B"` |
| `first` | Uppercase first ASCII alphanumeric char; `#` if none/digit | `"Blade Runner"` -> `"B"`, `"2001"` -> `"#"` |
| `stripArticle` | Remove leading `The `, `A `, `An ` (case-insensitive) | `"The Matrix"` -> `"Matrix"` |
| `sortable` | Move leading `The `, `A `, `An ` to trailing `, <Article>` | `"The Matrix"` -> `"Matrix, The"` |
| `trim` | Trim leading/trailing ASCII spaces and collapse double spaces | `" A  B "` -> `"A B"` |
| `02` / `03` | Zero-pad numeric string to width 2 or 3 | `"7"` -> `"07"` |

Unknown renderer names or malformed `replace(...)` arguments return `RenameError::InvalidTemplate`.

### 3.3 Rich `RenameMetadata` Fields & Tokens (`libs/FileCore/RenamerEngine.h`)

Append optional default-initialized fields to `RenameMetadata` (100% backward-compatible):

```cpp
std::string originalTitle{}; ///< Original-language title.
std::string sortTitle{};     ///< Explicit sort title (falls back to title if empty).
std::string movieSet{};      ///< Collection / franchise name.
std::string edition{};       ///< Release edition (e.g. "Director's Cut").
std::string mediaSource{};   ///< Source tag (e.g. "BluRay", "WEB-DL").
std::string imdb{};          ///< IMDb ID (e.g. "tt0133093").
std::string tmdb{};          ///< TMDb ID (e.g. "603").
std::string certification{}; ///< Content rating (e.g. "PG-13").
std::string rating{};        ///< Formatted rating string (e.g. "8.7").
```

- `sortTitle` falls back to `meta.title` when empty (same pattern as `showTitle`).
- `rating` truthiness treats `""`, `"0"`, `"0.0"` as false; any non-zero string as true.
- Existing `season:02`, `episode:02`, `track:02`, `disc:02` continue to work verbatim alongside `;02`.

---

## 4. Safety & Compliance Invariants

- **Zero `std::regex`:** All parsing and rendering use bounded `std::string_view` scans (CERT/stack-safety invariant).
- **Internal recursion bound:** `kMaxIfDepth = 8U` enforced directly inside `evalRange()`.
- **Bounded expansion:** `kMaxOutputLen = 1024U`, `kMaxTokenCount = 64U`, `kMaxRenderers = 8U`.
- **CERT STR37-C:** Use `AsciiUtils` (`toLowerAscii`, `toUpperAscii`, `isAsciiAlpha`, `isAsciiDigit`) instead of `<cctype>` on `char`.
- **Zero Qt:** `RenamerRenderer.{h,cpp}` lives in `libs/FileCore` (Tier 1 Core).
- **Explicit `static_cast`**, `<cstdint>`/`<cstddef>` IWYU, `{}` on all `if`, function names `< 30` chars.

---

## 5. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `libs/FileCore/RenamerRenderer.{h,cpp}` and register in `libs/FileCore/CMakeLists.txt` | Compiles cleanly with 0 warnings |
| **2** | Append rich fields to `RenameMetadata` in [RenamerEngine.h](../libs/FileCore/RenamerEngine.h) and upgrade `renderTemplate()` in [RenamerEngine.cpp](../libs/FileCore/RenamerEngine.cpp) with bounded `evalRange()` | `TestFileCore` and `TestMediaCore` compile with 0 warnings |
| **3** | Add comprehensive unit, edge-case, and MC/DC tests in [TestRenamerEngine.cpp](../tests/FileCoreTests/TestRenamerEngine.cpp) | All new + existing renamer/config tests pass |
| **4** | Run full CTest suite, static compliance checks (`iwyu`, `function_lengths`, `type_conversions`, `relative_paths`), and mark row *Implemented* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | Full CTest + compliance checks pass |

---

## 6. Edge-Case & Characterization Test Matrix

| Category | Cases Covered |
| :--- | :--- |
| **Conditionals** | `${if hdr} [${hdr}]${end}` (true & false), `${if ...}...${else}...${end}`, `${if !hdr}SDR${end}`, numeric truthiness (`year=0` vs `2021`, `rating="0.0"` vs `"8.7"`), nested conditionals up to depth 8. |
| **Malformed Conditionals** | Unclosed `${if}`, orphan `${else}`, orphan `${end}`, depth 9 exceeds `kMaxIfDepth`, nested `${if}` with unclosed inner block -> `RenameError::InvalidTemplate`. |
| **Renderers & Chaining** | `lower`, `upper`, `title`, `ascii` (`"Amélie"`, `"Über"`, `"Straße"`, `"Æon"`), `dot`, `underscore`, `dash`, `replace(a,b)`, `first` (`"Blade Runner"->"B"`, `"2001"->"#"`, `""->""`), `stripArticle` & `sortable` (`"The Matrix"`, `"A Few Good Men"`, `"Theme"` unchanged, `"The"` unchanged), `trim`, `02`/`03`, chained `${title;stripArticle;ascii;lower;underscore}`. |
| **Malformed Renderers** | Unknown renderer `${title;bogus}`, empty `replace(,x)`, missing paren `${title;replace(a,b}`, > `kMaxRenderers` chain -> `RenameError::InvalidTemplate`. |
| **Rich Tokens** | `originalTitle`, `sortTitle` (with fallback to `title`), `movieSet`, `edition`, `mediaSource`, `imdb`, `tmdb`, `certification`, `rating`. |
| **Safety Bounds** | Expansion exceeding `kMaxOutputLen` returns `RenameError::InvalidTemplate`; total tokens > `kMaxTokenCount` rejected. |
