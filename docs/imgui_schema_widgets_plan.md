# Implementation Plan: `tfm-scraper-gui` Interactive `configSchema()` Widgets (*Implemented*)

> Parent plan: [imgui_scraper_features_plan.md](imgui_scraper_features_plan.md) (Section 3.1) | Related: [imgui_scraper_app_plan.md](imgui_scraper_app_plan.md) | [scraper_default_base_url_plan.md](scraper_default_base_url_plan.md)

Focused implementation plan to replace the text-only `configSchema()` loop in [apps/scraper-imgui/main.cpp](../apps/scraper-imgui/main.cpp) with real, validated Dear ImGui widgets for **all 7 `ScraperOptionType` variants** — immediately fixing TMDb's alternate-server toggle and every other provider option (`AniDb`, `Fanart`, `Imdb`, `Mpdb`, `OpenSubtitles`, `Tmdb`, `Trakt`, `Tvdb`).

Also adds the missing core config fields (`Timeout (ms)`, `Allow Private Base URL` with SSRF warning), dirty-state tracking, and `Secret` buffer zeroization.

---

## 1. Exact Current Gap

In [apps/scraper-imgui/main.cpp](../apps/scraper-imgui/main.cpp), `form.rows()` is rendered with:
```cpp
for (const auto& row : form.rows()) {
    ImGui::TextUnformatted(row.def.label.empty() ? row.def.key.c_str()
                                                 : row.def.label.c_str());
}
```
Additionally, `SchemaFormModel` does not yet expose `timeoutMs()` / `setTimeoutMs()` / `allowPrivate()`, and there are no per-option string buffers for `Text` / `Secret` rows.

---

## 2. Architecture & File Layout

Keep `main.cpp` small and isolate schema rendering into a dedicated view helper pair inside `apps/scraper-imgui/`:

```
apps/scraper-imgui/
├── SchemaFormModel.h/.cpp   # + timeoutMs(), setTimeoutMs() (clamped [500, 120000]),
│                            #   allowPrivate()
├── SchemaWidgets.h/.cpp     # Widget buffer store (zeroizes Secret on clear/destroy)
│                            #   + drawSchemaForm(form, buffers)
├── main.cpp                 # Calls drawSchemaForm(), shows Timeout, AllowPrivate,
│                            #   dirty '*' marker, and switches provider cleanly
└── CMakeLists.txt           # Add SchemaWidgets.{h,cpp} to tfm-scraper-gui target
```

### Mermaid Diagram: Widget Sync & Secret Zeroization Flow

```mermaid
flowchart TD
    LOAD["loadProvider(idx)"] --> ZERO["buffers.clearSecrets()<br/>(secureZero all Secret bufs)"]
    ZERO --> FILL["buffers.syncFromModel(form)<br/>(copy Text/Secret into char[512])"]
    FILL --> DRAW["drawSchemaForm(form, buffers)"]
    DRAW --> VIS{"def.visible?"}
    VIS -->|No| SKIP["Skip"]
    VIS -->|Yes| WID["PushID(key) -> Render widget<br/>(Bool/Text/Secret/Int/Select/MultiSelect/SectionLabel)"]
    WID --> TIP["If description non-empty:<br/>hover tooltip"]
    TIP --> CHG{"Changed?"}
    CHG -->|Yes| SET["form.setRowValue(key, newVal)<br/>(marks dirty = true)"]
    CHG -->|No| POP["PopID()"]
    SET --> POP
```

---

## 3. Widget Mapping Specification (All 7 `ScraperOptionType` Values)

| `ScraperOptionType` | ImGui Widget (1.86+ compatible) | State & Validation |
| :--- | :--- | :--- |
| **`SectionLabel`** | `ImGui::Spacing(); ImGui::Separator(); ImGui::TextDisabled("%s", label);` | Display only; never persisted. |
| **`Bool`** | `ImGui::Checkbox(label, &b)` | Calls `form.setRowValue(key, makeBool(b))` on toggle. |
| **`Text`** | `ImGui::InputText(label, buf.data(), buf.size())` | Uses `std::array<char, 512U>` from `SchemaWidgetState`; calls `makeText()`. |
| **`Secret`** | `ImGui::InputText(label, buf.data(), buf.size(), ImGuiInputTextFlags_Password)` | Scrubbed via `secureZero()` on provider switch, **Reset Defaults**, and destructor. |
| **`Int`** | `ImGui::InputInt(label, &v)` | Clamps to `[minInt, maxInt]` when `minInt < maxInt`; displays range hint in label/tooltip. |
| **`Select`** | `ImGui::Combo(label, &idx, getter, ...)` | Uses `def.choices` verbatim; falls back to index `0` if stored value is absent. |
| **`MultiSelect`** | Indented `ImGui::Checkbox(choice, &checked)` per entry | Builds deduplicated `std::vector<std::string>` via `makeList()`. |

- **`visible == false`:** Skipped completely in `drawSchemaForm()`.
- **`description` tooltip:** Attach `if (!def.description.empty() && ImGui::IsItemHovered()) { ImGui::SetTooltip("%s", def.description.c_str()); }`.
- **Core config controls:**
  - `API Key` (`Password` input, existing).
  - `Base URL` (pre-filled with `effectiveBaseUrl()`, existing).
  - `Timeout (ms)` (`ImGui::InputInt`, clamped `[500, 120000]`).
  - `Allow Private / Local Base URL` (`ImGui::Checkbox` + amber `ImGui::TextColored` warning when checked: `"SSRF guard relaxed"`).
  - Dirty marker: append `" *"` to provider header line when `form.isDirty()` and emit a log warning if switching providers with unsaved changes.

---

## 4. `SchemaFormModel` Additions (Headless, Unit-Testable)

```cpp
/// @brief Return current request timeout in milliseconds.
[[nodiscard]] std::uint32_t timeoutMs() const noexcept { return timeoutMs_; }

/// @brief Set request timeout clamped to [500, 120000] ms and mark form dirty.
void setTimeoutMs(std::uint32_t ms) noexcept;

/// @brief Return whether private/loopback baseUrl targets are allowed.
[[nodiscard]] bool allowPrivate() const noexcept { return allowPrivate_; }
```

---

## 5. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **Extend `SchemaFormModel.{h,cpp}`:**
   - Add `timeoutMs()`, `setTimeoutMs()` (clamped `[500, 120000]`), and `allowPrivate()`.
   - Verify: `TestScraperImGui` asserts default `10000`, clamping low (`10 -> 500`) / high (`999999 -> 120000`), dirty flag, and `toConfig()` round-trip.
2. **Add `SchemaWidgets.{h,cpp}` and update `apps/scraper-imgui/CMakeLists.txt`:**
   - Implement `SchemaWidgetState` (per-key `std::array<char, 512U>`, RAII destructor calling `secureZero()` on all secret buffers, `syncFromModel()`, `clearSecrets()`).
   - Implement `drawSchemaForm(SchemaFormModel& form, SchemaWidgetState& state)`.
   - Zero `ImGui` headers inside `ScraperUiCore` (only inside `SchemaWidgets.{h,cpp}` linked into `tfm-scraper-gui`).
3. **Wire into `apps/scraper-imgui/main.cpp`:**
   - Call `widgetState.syncFromModel(form)` on provider load and **Reset Defaults**.
   - Render `Timeout (ms)`, `Allow Private / Local Base URL` (+ amber SSRF warning), dirty `*` indicator, and `drawSchemaForm(form, widgetState)`.
   - Scrub `widgetState.clearSecrets()` on shutdown.
4. **Build, smoke-test & compliance gate:**
   - Verify: `cmake --build /tmp/tfm-build-curl --target tfm-scraper-gui TestScraperImGui` passes with **0 warnings under `-Werror`**.
   - Verify: `ctest --test-dir /tmp/tfm-build-curl --output-on-failure` passes 100%.
   - Verify: `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict` pass.

---

## 6. Edge-Case & Regression Test Matrix

| Area | Case | Expected Result |
| :--- | :--- | :--- |
| **`timeoutMs`** | `setTimeoutMs(0)` / `setTimeoutMs(999999)` | Clamped to `500` / `120000`; `isDirty() == true` |
| **`allowPrivate`** | `setAllowPrivate(true)` -> `toConfig()` -> `resetToDefaults()` | `true` preserved in config; reset restores `false` |
| **All 32 providers** | Load schema & verify every `Bool`/`Int`/`Text`/`Secret`/`Select`/`MultiSelect` row | Valid buffer init, zero ID collisions, hidden rows skipped |
| **`Secret` scrub** | Switch from `fanart` (`clientKey`) to `tmdb`, or **Reset Defaults** | Secret buffer zeroized via `secureZero()` |
| **`Int` bounds** | `AniDbScraper` `numberOfTags` (`[0, 100]`) | Clamped inside range in UI and `toConfig()` |
| **Persist round-trip** | Toggle TMDb alternate server checkbox -> **Save Config** -> reload | Checkbox reloads checked from `scrapers/tmdb.json` |

---

## 7. Out of Scope / Deferred

- **Capability tabs, `Doctor` table, `Pins & Retry`, `ImGuiTheme`, `TextureCache`:** Tracked in Sections 3.2–3.5 of [imgui_scraper_features_plan.md](imgui_scraper_features_plan.md).
- **Qt6 `ScraperSettingsDialog`:** Already renders all 7 `ScraperOptionType` widgets.
