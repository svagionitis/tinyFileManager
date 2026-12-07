# AGENTS.md — tinyFileManager Agent Guide

Universal entry point for AI coding agents working in this repository. Detailed rules, skills, and lifecycle hooks live under `.agents/`.

## 1. Architecture & Layer Boundaries

- **Tier 1 — Core Libraries (`libs/*` not ending in `Qt`):** Pure C++17 (`FileCore`, `MediaCore`, `ScraperCore`, `SyncCore`, and any future non-Qt library) with minimum external dependencies. **Zero Qt dependencies** (`#include <Q...>` is strictly banned).
- **Tier 2 — Qt6 Adapters (`libs/*Qt`):** Isolates Qt 6 integration (`FileManagerQt` and any future `*Qt` adapters).
- **Tier 3 — Applications (`apps/cli`, `apps/tui`, `apps/gui-qt`):** Presentation layer; `apps/cli` (`tfm-cli`) and `apps/tui` (`tfm-tui`) link Tier 1 Core only (zero Qt); `apps/gui-qt` (`tfm-gui`) communicates only with Tier 2.
- **File Layout:** Co-locate `.h` and `.cpp` in the same directory (no split `include/` and `src/`). Use `#pragma once`.
- **Cross-Platform:** Filesystem, network, and TLS drivers must compile and run on Linux (POSIX) and Windows (Win32 / Winsock2) behind abstract interfaces (`IFileSystem`, `ITransport`, `IHttpClient`).
- **Wire-Protocol & Schema Spec Sync:** Changes altering bytes on the wire or persisted schemas (MQTT sync topics/payloads, NFO XML schema, SQLite migrations) must update the matching spec under `docs/protocols/` in the same change.

## 2. Non-Negotiable C++17 & Safety Invariants

- **MISRA C++:2023 & SEI CERT C++:** Explicit `static_cast` for signed/unsigned conversions (`INT31-C`); locale-independent ASCII helpers instead of `<cctype>` on `char` (`STR37-C`); zero heap allocations inside `noexcept` fast paths (`MqttCodec`, `FileClassifier`, path token scans — `ERR55-CPP`).
- **Untrusted Input Safety:** Enforce explicit internal recursion depth bounds in recursive parsers (NFO XML, scraper JSON, MQTT packets, renamer templates); **ban `std::regex`** on untrusted network/disk payloads; reject path traversal (`..`, NUL bytes).
- **RAII & Types:** No raw `new`/`delete`; initialize variables with `{}`; apply `[[nodiscard]]` on status/safety returns; explicitly `#include <cstdint>` / `<cstddef>` and qualify `std::uint8_t`, `std::int32_t`, `std::size_t` (strict IWYU).
- **Comments & Style:** Write code first; comment only non-obvious invariants (**why**, not **what**); never reference the chat/prompt in comments; use ASCII-only punctuation (`-`, `->`, `x`, `...`) in C++ source; keep function names `< 30` chars; use `{}` on all `if` statements.
- **Docs:** All file paths and links in Markdown and comments must be **relative** (POSIX `/`). Include both ASCII and Mermaid diagrams when adding diagrams.

## 3. Working Agreements

- **Think Before Coding:** State assumptions explicitly; ask before guessing on ambiguous requirements.
- **Simplicity First & Surgical Changes:** Minimum code for the task; no speculative abstractions; never reformat or comment unchanged code; remove only orphans your changes created.
- **Goal-Driven Execution:** Plan code changes as verifiable steps (`Step -> verify: [check]`). Write a failing test first for bug fixes.
- **Regression & DO-178C-Inspired Verification:** Audit blast radius and confirm a green baseline before editing; lock bug fixes with RED-then-GREEN + boundary tests; apply MC/DC independence vectors and systematic I/O/network fault injection on Tier 1 Core parsers/codecs/state machines; never disable or weaken existing tests; run the full CTest suite and applicable sanitizers before sign-off.
- **Read Hygiene:** Avoid reading `build/**` or `.git/**` unless debugging build output.
- **Never Bypass Hooks:** Never pass `--no-verify` (`-n`) to `git commit` or `git push` (enforced by `.agents/hooks.json`).

## 4. Quick Commands

See [commands.md](.agents/docs/commands.md) for the full reference:

```powershell
# Windows fast iteration build & test
.\scripts\Build.ps1 -Config RelWithDebInfo -Target <Target> -RunTests
```

```bash
# Linux build, sanitizers & compliance checks
./scripts/build.sh
./scripts/ci_sanitize_runner.sh [asan|ubsan|tsan|all]
python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files <files> --strict
python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict
python3 scripts/verify_function_lengths.py libs tests
python3 scripts/verify_type_conversions.py libs tests
```

## 5. Customizations Index

- **Always-On Rules:** [communication.md](.agents/rules/communication.md), [architecture.md](.agents/rules/architecture.md), [compliance.md](.agents/rules/compliance.md), [regression-prevention.md](.agents/rules/regression-prevention.md), [verification-checklist.md](.agents/rules/verification-checklist.md)
- **Scoped Rules (`glob` / `model_decision`):** [cpp17-raii.md](.agents/rules/cpp17-raii.md), [iwyu-cstdint.md](.agents/rules/iwyu-cstdint.md), [zen-principles.md](.agents/rules/zen-principles.md), [domain-modeling.md](.agents/rules/domain-modeling.md), [relative-paths-docs.md](.agents/rules/relative-paths-docs.md), [testing.md](.agents/rules/testing.md), [doxygen.md](.agents/rules/doxygen.md), [git-commits.md](.agents/rules/git-commits.md)
- **Skills (`.agents/skills/`):** `code-review`, `cpp-verification`, `diagnosing-bugs`, `domain-modeling`, `doxygen-docs`, `git-commit`, `iwyu-cstdint`, `mcdc-verification`, `new-protocol-lib`, `regression-prevention`, `relative-paths-docs`, `safe-feature-addition`, `sanitize-and-tidy`, `security-audit`, `tdd-bug-fixing`
- **Lifecycle Hooks:** [hooks.json](.agents/hooks.json) -> [block_no_verify.py](.agents/scripts/block_no_verify.py)
