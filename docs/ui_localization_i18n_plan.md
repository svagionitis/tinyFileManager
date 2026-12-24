# Implementation Plan: UI Localization (i18n)

> Related docs: [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md) | [client_feature_parity.md](client_feature_parity.md)

## 1. Problem Statement

Section **2.8 (Qt6 Desktop UI Workflows — UI Localization (i18n))** of [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L161) notes that `tfm-gui` is currently English-only with hard-coded `QStringLiteral(...)` labels.

[AppConfig.h](../libs/MediaCore/AppConfig.h#L24) already persists `std::string language{"en"};` in `config.json`, but [main.cpp](../apps/gui-qt/main.cpp) and [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp) do not load any `QTranslator` or respond to `QEvent::LanguageChange`.

---

## 2. Target Architecture

### ASCII Diagram: Qt6 Linguist Localization Flow

```
+-------------------------------------------------------------------------------+
|  config.json (AppConfig::language: "en" | "system" | "de" | "el" | "fr" ...)  |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  apps/gui-qt/I18nManager.{h,cpp}                                              |
|    - isValidLocaleTag(tag): strict [A-Za-z0-9_-], len <= 16 (no traversal)    |
|    - resolveLanguage(tag): "system" -> QLocale::system().name()               |
|    - applyLanguage(QCoreApplication&, tag): loads :/i18n/tfm_<lang>.qm        |
|      * "en" -> remove active translator (zero overhead, source strings)       |
|      * missing .qm -> fallback cleanly to English without error/crash         |
+-------------------------------------------------------------------------------+
                                |
                                v  QEvent::LanguageChange
+-------------------------------------------------------------------------------+
|  apps/gui-qt/MainWindow + Core Dialogs                                        |
|    - User-facing strings wrapped in tr("...")                                 |
|    - changeEvent() -> retranslateUi() updates menus, nav rail, tabs, buttons  |
+-------------------------------------------------------------------------------+
                                |
                                v
+-------------------------------------------------------------------------------+
|  apps/gui-qt/i18n/                                                            |
|    tfm_en.ts (source template)  |  tfm_de.ts, tfm_el.ts, tfm_fr.ts, tfm_es.ts |
|    Optional CMake Qt6::LinguistTools -> compiles .qm into :/i18n/ resources   |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Startup & Runtime Switch Flow

```mermaid
flowchart TD
    CFG["AppConfig::language<br/>(config.json)"] --> VAL["I18nManager::isValidLocaleTag()"]
    VAL -->|Invalid| EN["Fallback: English (Remove QTranslator)"]
    VAL -->|Valid| SYS{"tag == 'system'?"}
    SYS -->|Yes| QLOC["QLocale::system().bcp47Name()"]
    SYS -->|No| LANG["Use Explicit Tag"]
    QLOC --> LOAD["Load :/i18n/tfm_&lt;lang&gt;.qm"]
    LANG --> LOAD
    LOAD -->|Found| INST["QCoreApplication::installTranslator()"]
    LOAD -->|Missing| EN
    INST --> EV["Qt Emits QEvent::LanguageChange"]
    EV --> RETR["MainWindow::retranslateUi()"]
```

---

## 3. Detailed Component Design

### 3.1 Locale Validation & Translator Manager (`apps/gui-qt/I18nManager.{h,cpp}`)

- `static bool isValidLocaleTag(std::string_view tag) noexcept`
  - Accepts only ASCII `[A-Za-z0-9_-]`, length `1..16`.
  - Rejects empty strings, `..`, `/`, `\`, `:`, NUL bytes, and whitespace (prevents Qt resource/path traversal).
- `static std::string normalizeLocaleTag(std::string_view tag)`
  - Lowercases via `AsciiUtils::toLowerAscii` (CERT STR37-C); resolves `"system"` via `QLocale::system().name()`.
- `bool applyLanguage(QCoreApplication& app, std::string_view tag)`
  - Removes previous `QTranslator` first (prevents stacked translator leaks).
  - For `"en"` (or `"en_us"` / `"en-us"`), leaves source strings active and returns `true`.
  - Attempts `translator_->load(":/i18n/tfm_" + lang + ".qm")`, falling back to base subtag (e.g., `"el_gr"` -> `"el"`).
  - Returns `false` and restores English gracefully if no matching `.qm` exists.
- `static QVector<LocaleOption> availableLanguages()`
  - Returns `{ "en", "English" }`, `{ "system", "System Default" }`, plus entries whose `.qm` resource is embedded.

### 3.2 CMake & Qt Linguist Integration (`apps/gui-qt/CMakeLists.txt`)

- Find `Qt6 COMPONENTS LinguistTools QUIET` (optional so minimal build environments without `lrelease`/`lupdate` keep building cleanly).
- Store translation source files under `apps/gui-qt/i18n/`:
  - `tfm_de.ts`, `tfm_el.ts`, `tfm_fr.ts`, `tfm_es.ts` (initial catalog covering `MainWindow` navigation, toolbar, inspector tabs, and common dialogs).
- When `Qt6::LinguistTools` is found, compile `.ts` -> `.qm` via `qt_add_translations()` (or `qt_create_translation()`) under resource prefix `/i18n`.
- Zero changes to Tier 1 Core (`libs/FileCore`, `libs/MediaCore`, `libs/ScraperCore`, `libs/SyncCore` remain strictly zero-Qt).

### 3.3 Startup & Settings Wiring (`apps/gui-qt/main.cpp`, `MainWindow.{h,cpp}`)

1. In [main.cpp](../apps/gui-qt/main.cpp), call `i18nManager.applyLanguage(app, controller.appConfig().language)` before constructing `MainWindow`.
2. In `MainWindow`, override `changeEvent(QEvent* event)` to call `retranslateUi()` on `QEvent::LanguageChange`, updating:
   - Nav rail items (`Files`, `Movies`, `TV Shows`, `Music`, `Sync`, `Duplicates`, `Storage`)
   - Inspector tab titles (`Media Files`, `Details`, `Raw NFO`, `Traffic`)
   - Primary toolbar actions and status labels
3. Wrap user-facing literals incrementally with `tr("...")`, leaving technical/protocol identifiers (`MKV`, `HEVC`, `IMDb`, `TMDb`, CLI flags) untranslated.
4. Keep `tfm-cli` and `tfm-tui` English/ASCII by default so scripted CLI output stays deterministic.

### 3.4 Language Selector UI

- Add a `Language` combo box in `ScanSettingsDialog` (or Settings view) bound to `AppConfig::language` and persisted via `ModuleConfigStore::saveApp()`.
- Selecting a language applies `I18nManager::applyLanguage()` immediately and triggers live retranslation without restarting `tfm-gui`.

---

## 4. Safety & Compliance Invariants

- **Zero Qt in Tier 1:** All `QTranslator` / `QLocale` code stays in `apps/gui-qt`.
- **Path/Resource Safety:** Strict locale tag allow-list (`[A-Za-z0-9_-]`, `<= 16` chars); never construct arbitrary filesystem paths from untrusted `config.json` `language` strings.
- **CERT STR37-C:** Use `AsciiUtils` for tag normalization instead of `<cctype>` on `char`.
- **Graceful Degradation:** Missing `Qt6::LinguistTools` or missing `.qm` files never break builds, startup, or unit tests.
- **Backward Compatibility:** Existing `config.json` files with `"language": "en"` keep identical UI output.

---

## 5. Implementation Steps & Verification Gates

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Add `apps/gui-qt/I18nManager.{h,cpp}` and register in `apps/gui-qt/CMakeLists.txt` | Compiles cleanly with 0 warnings (with and without `LinguistTools`) |
| **2** | Add `apps/gui-qt/i18n/tfm_{de,el,fr,es}.ts` catalogs and optional `.qm` generation | Valid XML `.ts` files; `.qm` compiles when `LinguistTools` present |
| **3** | Wire startup `applyLanguage()` in [main.cpp](../apps/gui-qt/main.cpp), `changeEvent()`/`retranslateUi()` in [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp), and `Language` selector | Switching language emits `QEvent::LanguageChange` and updates labels live |
| **4** | Add unit tests in `tests/FileManagerQtTests/TestFileManagerQt.cpp` | Invalid/traversal tags rejected, missing `.qm` falls back to English, `retranslateUi` smoke test passes |
| **5** | Run full CTest, static compliance checks, and mark row *Implemented* in [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md#L161) | Full CTest + compliance checks pass |

---

## 6. Edge-Case & Characterization Test Matrix

| Test Target | Cases Covered |
| :--- | :--- |
| `I18nManager` (`TestFileManagerQt.cpp`) | 1. `isValidLocaleTag()` accepts `"en"`, `"el"`, `"de_DE"`, `"pt-BR"`, `"system"`.<br>2. Rejects `""`, `"../etc/passwd"`, `"en/../../x"`, `"en\\foo"`, `"en\0x"`, and strings `> 16` chars.<br>3. `applyLanguage(app, "zz")` with no `.qm` falls back cleanly to English without crashing or leaving stale translators.<br>4. Switching `"el"` -> `"en"` removes the active translator cleanly.<br>5. `MainWindow` handles `QEvent::LanguageChange` cleanly in `offscreen` mode without crashing. |
| `AppConfig` (`TestModuleConfigs.cpp`) | Existing `language` field round-trips through `config.json` unchanged (already covered). |
