# Implementation Plan: `tfm-scraper-gui` Pins & Retry Queue Tab (*Implemented*)

> Parent plan: [imgui_scraper_features_plan.md](imgui_scraper_features_plan.md) (Section 3.4) | Related: [imgui_capability_tabs_plan.md](imgui_capability_tabs_plan.md) | [batch_retry_scheduler_plan.md](batch_retry_scheduler_plan.md)

Focused implementation plan for Section 3.4 of [imgui_scraper_features_plan.md](imgui_scraper_features_plan.md): add an always-on **Pins & Retry** tab to `ImGui::BeginTabBar("ProviderTabs")` in [apps/scraper-imgui/main.cpp](../apps/scraper-imgui/main.cpp) backed by `MatchPinStore` (`dataDir/match_pins.json`) and `BatchRetryQueue` / `BatchRetryRunner` (`dataDir/batch_retry.json`).

---

## 1. Exact Current Gaps

1. **`MatchPinStore`** ([libs/ScraperCore/MatchPinStore.h](../libs/ScraperCore/MatchPinStore.h)):
   - Exposes `pinMatch()`, `unpinMatch()`, `rejectCandidate()`, `clearRejections()`, `lookupPin()`, `isRejected()`, and `size()`.
   - Missing a read-only snapshot getter (`listEntries()`) and key-string removal helpers (`unpinKey()`, `clearRejKey()`) so a UI table can list and manage persisted pins/rejections without reconstructing `MatchPinKey`.
2. **`BatchRetryQueue`** ([libs/ScraperCore/BatchRetryQueue.h](../libs/ScraperCore/BatchRetryQueue.h)):
   - Exposes `collectDue(nowMs, maxItems)` (hides items not yet due).
   - Missing a read-only `listAll()` getter to show all queued items (both due and backing off).
3. **`tfm-scraper-gui`** ([apps/scraper-imgui/main.cpp](../apps/scraper-imgui/main.cpp)):
   - Loads/saves `match_pins.json` on Pin/Reject from the `Metadata` tab, but has no viewer/management UI.
   - Does not load `batch_retry.json` or expose **Prune Exhausted** / **Retry Due** (`BatchRetryRunner::runOnce()`).

---

## 2. Target Architecture

### ASCII Diagram: Pins & Retry Data Flow

```
+-------------------------------------------------------------------------------+
|  [ScraperCore (Minimal Additive Read/Key Helpers)]                            |
|    • MatchPinStore::listEntries() / unpinKey() / clearRejKey()                |
|    • BatchRetryQueue::listAll()                                               |
|         │                                                                     |
|         ▼                                                                     |
|  [apps/scraper-imgui/PinsRetryView.{h,cpp}] (ImGui 1.86)                      |
|    ├── Pins & Rejections Table (match_pins.json)                              |
|    │     Columns: Key | Pinned Provider | Pinned ID | Rejections | Actions    |
|    │     Buttons: Refresh | Unpin | Clear Rejections | Save                   |
|    └── Batch Retry Queue Table (batch_retry.json)                             |
|          Columns: Item Key | Kind | Provider | Attempts | Next Retry | Error  |
|          Buttons: Refresh | Prune Exhausted | Retry Due (worker) | Clear      |
|                                                                               |
|  Retry Due runs BatchRetryRunner::runOnce() on ScraperUiWorker                |
|    ──► never blocks the UI thread; refreshes snapshots when complete.         |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Tab Action Flow

```mermaid
flowchart TD
    TAB["Pins & Retry Tab"] --> PIN["MatchPinStore Actions"]
    TAB --> RET["BatchRetryQueue Actions"]

    PIN --> P_REF["Reload match_pins.json"]
    PIN --> P_UNP["unpinKey() / clearRejKey() + save()"]

    RET --> R_REF["Reload batch_retry.json"]
    RET --> R_PRN["pruneExhausted() + save()"]
    RET --> R_RUN["Retry Due -> ScraperUiWorker"]
    R_RUN --> RUNNER["BatchRetryRunner::runOnce()"]
    RUNNER --> STATS["Log RetryTickStats + Reload Snapshot"]
```

---

## 3. Minimal Additive Changes

### 3.1 `libs/ScraperCore/MatchPinStore.{h,cpp}` (Zero Breaking Changes)
- `[[nodiscard]] std::vector<std::pair<std::string, MatchPinEntry>> listEntries() const;`
  - Returns sorted snapshot copies of `(mapKey, entry)` pairs (same order as `entries_`).
- `bool unpinKey(std::string_view mapKey);`
  - Clears `pinnedId` / `pinnedProvider` for `mapKey`; erases row if `rejectedKeys` is also empty. Returns `true` if a pin existed.
- `bool clearRejKey(std::string_view mapKey);`
  - Clears `rejectedKeys` for `mapKey`; erases row if `pinnedId` is unset. Returns `true` if rejections existed.

*(No JSON schema changes; no existing method signatures altered.)*

### 3.2 `libs/ScraperCore/BatchRetryQueue.{h,cpp}` (Zero Breaking Changes)
- `[[nodiscard]] std::vector<RetryItem> listAll() const;`
  - Returns all queued items sorted by `nextRetryAtMs` ascending (matches `collectDue()` ordering without filtering out future items).

*(No JSON schema changes; no existing method signatures altered.)*

### 3.3 `apps/scraper-imgui/PinsRetryView.{h,cpp}` (`tfm-scraper-gui`)
- **`struct PinsRetryState final`**
  - `std::vector<std::pair<std::string, tfm::scraper::MatchPinEntry>> pinRows{};`
  - `std::vector<tfm::scraper::RetryItem> retryRows{};`
  - `std::int32_t maxAttempts{static_cast<std::int32_t>(BatchRetryQueue::kDefaultMaxAttempts)};`
- **`enum class PinsRetryActionKind : std::uint8_t`**
  - `None`, `PinsRefresh`, `PinUnpin`, `PinClearRej`, `RetryRefresh`, `RetryPrune`, `RetryRunDue`, `RetryRemoveOne`, `RetryClearAll`.
- **`struct PinsRetryAction final`**
  - `PinsRetryActionKind kind{PinsRetryActionKind::None};`
  - `std::string key{};`
- **`void drawPinsRetryTab(PinsRetryState&, std::int64_t nowMs, std::vector<PinsRetryAction>&)`**
  - Top panel: **Match Pins & Rejections** (`ImGui::BeginTable("PinsTable", 5, ...)`):
    - `Key`, `Provider`, `Pinned ID`, `Rejections` (count + comma-separated tooltip on hover), `Actions` (**Unpin**, **Clear Rej**).
  - Bottom panel: **Batch Retry Queue** (`ImGui::BeginTable("RetryTable", 6, ...)`):
    - Toolbar: **Refresh**, `Max Attempts` (`InputInt` clamped `[1, 50]`), **Prune Exhausted**, **Retry Due**, **Clear Queue**.
    - Columns: `Item Key`, `Provider`, `Attempts`, `Status` (`"Due"` in amber or `"Backoff (+Xs)"` muted), `Last Error`, `Action` (**Drop**).
  - Compatible with Ubuntu `libimgui-dev 1.86`.

### 3.4 `apps/scraper-imgui/main.cpp`
- Own `tfm::scraper::BatchRetryQueue retryQueue{}` and `const std::string retryPath{dataDir + "/batch_retry.json"}`.
- Load `retryQueue.load(fs, retryPath)` at startup and populate `pinsRetryState` snapshots from `pinStore.listEntries()` and `retryQueue.listAll()`.
- Refresh `pinsRetryState.pinRows` whenever the `Metadata` tab pins/rejects a candidate.
- On **Retry Due**: submit a `ScraperUiWorker` task that calls `BatchRetryRunner::runOnce(nowUtcMs(), cancel)` with a safe provider lookup handler (returns `RetryDisposition::RetryableFail` with `ScraperError::InvalidConfig` when offline/unconfigured, never blocking the UI thread).
- Refresh `pinsRetryState` snapshots safely on the UI thread after worker completion.

---

## 4. Safety & Compliance Invariants

- **Traversal & atomic saves:** Reuse `MatchPinStore::save()` / `BatchRetryQueue::save()` (already reject `..`, NUL, and oversized JSON).
- **Zero secret leaks:** Neither `MatchPinEntry` nor `RetryItem` stores API keys or query strings.
- **No UI blocking:** `BatchRetryRunner::runOnce()` executes exclusively on `ScraperUiWorker` with cooperative `CancelToken`.
- **Backward compatibility:** Existing `MatchPinStore`, `BatchRetryQueue`, and `BatchRetryRunner` behavior, defaults, and JSON schemas remain untouched.
- **Zero Qt / IWYU / `-Werror` / ImGui 1.86:** Strict `<cstdint>`, `<cstddef>`, `<utility>`, `<vector>`, `<string>`, `<string_view>`.

---

## 5. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Add `MatchPinStore::{listEntries, unpinKey, clearRejKey}` and `BatchRetryQueue::listAll()`:**
   - Verify: `ScraperCore` compiles with zero warnings and zero Qt.
2. **Add `PinsRetryView.{h,cpp}` and wire into `apps/scraper-imgui/{CMakeLists.txt,main.cpp}`:**
   - Add always-on **Pins & Retry** tab to `ProviderTabs` and refresh snapshots on mutations.
   - Verify: `tfm-scraper-gui` compiles and links cleanly; `--help` exits `0`.
3. **Add unit & edge-case tests (`TestScraperImGui.cpp` + `ScraperCore` tests if appropriate):**
   - `MatchPinStore`: `listEntries()` sorted order, `unpinKey()` keeping rejections, `unpinKey()` deleting empty row, `clearRejKey()` keeping pin, missing key returns `false`.
   - `BatchRetryQueue`: `listAll()` returns both due and future items sorted by `nextRetryAtMs`, empty queue returns empty vector.
   - `BatchRetryRunner`: `Retry Due` pass via `runOnce()` with offline/cancel/prune semantics.
   - Verify: full `ctest` suite passes (`100%`) with zero warnings.
4. **Run static compliance checks & update doc status:**
   - Run `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.
   - Mark this plan `(*Implemented*)`.
