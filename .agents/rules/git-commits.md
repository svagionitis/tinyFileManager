---
trigger: model_decision
description: "Apply when composing, reviewing, or formatting Git commit messages."
---

# Git Commit Instructions

When writing a commit message, follow these strict repository rules:

## 1. Subject Line Format
- **Format:** `<Scope>: <verb in imperative> <summary>`
  - Scope is PascalCase/CamelCase identifying the affected component:
    - `FileCore`: `libs/FileCore` scanning, hashing, renaming, tasks
    - `MediaCore`: `libs/MediaCore` entities, NFO XML, probe, SQLite catalog
    - `ScraperCore`: `libs/ScraperCore` SPI, TMDb/TVDb/OMDb/Fanart, meta-scraper
    - `SyncCore`: `libs/SyncCore` MQTT codec, sync engine, conflict resolution
    - `QtAdapter`: `libs/FileManagerQt` QObject/QAbstractItemModel adapters
    - `Cli`: `apps/cli` (`tfm-cli`) command-line client
    - `Tui`: `apps/tui` (`tfm-tui`) interactive terminal UI client
    - `AppQt`: `apps/gui-qt` (`tfm-gui`) Qt6 desktop GUI application
    - `Tests`: Unit, integration, and fuzz tests
    - `Docs`: Specifications, architecture docs, implementation plans
    - `CMake`: Build system, hardening flags, and sanitizers
  - Use `/` for multi-component changes (e.g., `MediaCore/Nfo:`, `AppQt/MovieView:`).
  - Use brace expansion for sibling units (e.g., `MqttCodec{,.cpp}:`).
- **Verb:** Use lowercase imperative mood immediately after the colon (`fix`, `add`, `implement`, `refactor`, `align`, `remove`, `configure`).
- **Punctuation:** Do not end the subject line with a period.
- **Length:** Target <= 50 characters when possible; 72 characters is the absolute hard limit (especially with multi-component scopes).

## 2. Body Structure
- **Blank Line:** Separate subject and body with exactly one blank line.
- **Wrapping:** Manually hard-wrap all body lines at 72 characters.
- **Summary Paragraph:** Start with a brief overview explaining the problem, context, and rationale (*what* and *why*, not raw code diffs).
- **Component Breakdown:** Group technical details by component bullet points:
  ```text
  - libs/FileCore/ComponentName:
    - Detail specific design shifts or API adjustments.
    - Explain non-obvious fixes or invariants maintained.
  ```

