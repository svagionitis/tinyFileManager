---
name: diagnosing-bugs
description: >-
  Use this skill to systematically isolate, reproduce, and diagnose hard bugs, sync anomalies, scraper parsing regressions, and filesystem/network faults across all current and future codebase modules.
---

# Systematic Bug Diagnosis

This skill enforces a disciplined, hypothesis-driven diagnostic loop for defects, NFO/JSON parsing errors, renamer edge cases, MQTT sync issues, and memory/concurrency faults across the **entire codebase**—enforcing standards on all existing libraries (`libs/FileCore`, `libs/MediaCore`, `libs/ScraperCore`, `libs/SyncCore`, etc.) as well as **any future or newly added libraries** in this repository.

It strictly prevents speculative trial-and-error patching by requiring a reproducible, deterministic feedback loop before any fix is attempted.

---

## 1. Diagnostic Philosophy

1. **No Fixes Without Diagnosis:**
   - Never speculate or patch production code until the root cause is isolated and demonstrated with a failing check.
2. **Deterministic Feedback Loop First:**
   - Construct a minimal, deterministic reproducer that goes **RED** exclusively on the defect.
3. **Verify Diagnostic Seams:**
   - Ensure the diagnostic test exercises genuine production parsers, trackers, or network validators rather than a shallow test mock.
4. **Sanitize Telemetry & Security Data:**
   - Redact camera credentials, IP addresses, drone coordinates, or internal telemetry tokens using `<REDACTED>`.

---

## 2. Universal Diagnostic Seam Policy for Any New Library

Whenever a new library or component is added to `libs/`, it must be architected with clear diagnostic seams from the beginning:

```
+-------------------------------------------------------------------------------+
|                    NEW LIBRARY DIAGNOSTIC SEAM PRINCIPLE                      |
|                                                                               |
|   New Library (`libs/<Name>`)                                                 |
|         │                                                                     |
|         ├── [Decouple I/O from Logic]:                                        |
|         │     Parsers and algorithms must accept buffers/spans/iterators,     |
|         │     never directly calling hardware sockets or files internally.    |
|         │                                                                     |
|         ├── [Mockable Transport / System Boundaries]:                         |
|         │     Hardware interfaces must implement abstract contracts           |
|         │     (e.g., ITransport, ISensor) to allow mock injection in tests.   |
|         │                                                                     |
|         └── [Deterministic Seams for Reproducers]:                            |
|               Unit tests in `tests/<Name>Tests/` must be able to replay       |
|               recorded raw byte sequences, synthetic inputs, or edge values.  |
+-------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    A["New Library Added: libs/&lt;NewModule&gt;"] --> B["Architect Decoupled Diagnostic Seams"]
    B --> C1["Pure Logic / Parsing Layer<br/>(Accepts buffers/views, 0-heap noexcept)"]
    B --> C2["Hardware / Network Abstraction<br/>(Interfaces like ITransport / ISensor)"]
    
    C1 --> D["Diagnostic Test Harness in tests/&lt;NewModule&gt;Tests/"]
    C2 --> D
    
    D --> E["Enables Deterministic Bug Diagnosis<br/>(Synthetic replay & mock injection)"]
```

---

## 3. Architecture & Diagnostic Workflow

### ASCII Diagram: Systematic Diagnostic Process

```
+-------------------------------------------------------------------------------+
|                       SYSTEMATIC DIAGNOSTIC PROCESS                           |
|                                                                               |
|   1. Symptom Intake (Sync conflict, scraper parse error, rename failure, crash) |
|         │                                                                     |
|         ▼                                                                     |
|   2. Formulate Root-Cause Hypothesis                                          |
|      (Path escaping? XML depth? MQTT split packet? SQLite lock? bad_alloc?)   |
|         │                                                                     |
|         ▼                                                                     |
|   3. Build Deterministic Reproducer (Select Subsystem Seam):                  |
|         ├── [FileCore]: Virtual tree replay via MockFileSystem                |
|         ├── [MediaCore]: NFO XML fixture / in-memory SQLite catalog test      |
|         ├── [ScraperCore]: Recorded HTTP payload via MockHttpClient           |
|         ├── [SyncCore]: Byte fragmentation replay via MockTransport           |
|         └── [Memory / Threads]: ASan / UBSan / TSan execution                 |
|         │                                                                     |
|         ▼                                                                     |
|   4. Observe RED Failure (Must fail deterministically with expected reason)   |
|         │                                                                     |
|         ▼                                                                     |
|   5. Transition to TDD (Handoff to .agents/skills/tdd-bug-fixing)             |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Diagnostic Workflow

```mermaid
flowchart TD
    A["1. Symptom Intake<br/>(Failure report in any current or future library)"] --> B["2. Formulate Hypothesis<br/>(Boundary bug, memory fault, framing error)"]
    B --> C{"3. Select Subsystem Seam"}
    
    C -->|File / Renamer| D1["FileCore: MockFileSystem Virtual Tree Replay"]
    C -->|Media / NFO| D2["MediaCore: NFO Fixture & In-Memory SQLite"]
    C -->|Scraper / Sync| D3["ScraperCore / SyncCore: MockHttpClient & MockTransport"]
    C -->|Memory / Concurrency| D4["Sanitizer Run: ASan / UBSan / TSan"]
    
    D1 --> E["4. Execute Feedback Loop"]
    D2 --> E
    D3 --> E
    D4 --> E
    
    E --> F{"Fails Deterministically?"}
    F -->|No| G["Refine hypothesis / increase stress iterations / check race condition"]
    G --> E
    F -->|Yes (RED)| H["5. Hand off to .agents/skills/tdd-bug-fixing"]
```

---

## 4. Subsystem-Specific Reproducer Strategies

Select the appropriate reproducible diagnostic seam based on the failing component (existing or future):

| Subsystem Category | Typical Failure Modes | Reproducer Strategy | Target Seam |
| :--- | :--- | :--- | :--- |
| **File & Renamer** (`libs/FileCore`) | Path traversal, sidecar desync, UTF-8/Windows illegal chars | Replay virtual directory tree with `MockFileSystem` | `tests/FileCoreTests/` |
| **Media & NFO** (`libs/MediaCore`) | Malformed NFO XML, schema migration failure, probe truncation | Feed recorded `.nfo` and container headers into in-memory SQLite | `tests/MediaCoreTests/` |
| **Scrapers** (`libs/ScraperCore`) | HTTP 429/5xx, malformed JSON, meta-scraper merge priority | Replay recorded HTTP responses via `MockHttpClient` | `tests/ScraperCoreTests/` |
| **MQTT Sync** (`libs/SyncCore`) | Fragmented MQTT packets, QoS 1 redelivery, split-brain conflicts | Feed fragmented byte buffers through `MockTransport` | `tests/SyncCoreTests/` |
| **Concurrency** (Task Pool / Sync) | Cancel race, queue starvation, deadlock on shutdown | Run thread-stress harness with `-fsanitize=thread` | Multi-threaded test suites |

---

## 5. Seam Verification Checklist

Before accepting a reproducer as valid:
- [ ] Does the test exercise real production logic (e.g. `RenamerEngine`, `NfoCodec`, `MqttCodec`), rather than a shallow mock?
- [ ] For file operations, are edge paths (Unicode, long paths, collisions, `..`) exercised?
- [ ] In network receive paths, is `noexcept` checked to ensure memory allocation failure cannot occur (CERT ERR55-CPP)?
- [ ] For MQTT and NFO parsers, are split frames, truncated payloads, and malformed tags properly exercised?

---

## 6. Transition to Fix

Once the reproducer consistently fails:
1. Document the confirmed root cause in diagnostic notes.
2. Hand off to [`.agents/skills/tdd-bug-fixing`](../tdd-bug-fixing/SKILL.md) to implement the minimal, compliant fix.
3. Verify that the reproducer turns **GREEN**.
4. Run static and safety verification using [`.agents/skills/cpp-verification`](../cpp-verification/SKILL.md).
