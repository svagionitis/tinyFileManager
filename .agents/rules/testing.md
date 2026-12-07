---
trigger: glob
globs: "tests/**/*"
---

# Testing & Verification Standards

This rule governs automated testing, hardware-free simulation, and regression testing across the **entire codebase**—encompassing all current test targets and **any newly added libraries** in this repository.

---

## 1. Testing Architecture & Mock Seams

```
+-------------------------------------------------------------------------------+
|                       AUTOMATED TESTING & SEAM ARCHITECTURE                   |
|                                                                               |
|   tests/ (Unit, Regression & Concurrency Suites)                              |
|         │                                                                     |
|         ├── [FileCore Tests]: MockFileSystem scans, SHA-256, safe renamer     |
|         ├── [MediaCore Tests]: Kodi NFO round-trips, in-memory SQLite catalog |
|         ├── [ScraperCore Tests]: Recorded HTTP fixtures via MockHttpClient    |
|         ├── [SyncCore Tests]: Fragmented MQTT packets via MockTransport       |
|         └── [Future Modules]: Interface mocking (IFileSystem, ITransport...)  |
|         │                                                                     |
|         ▼                                                                     |
|   Deterministic CTest Execution (`ctest --output-on-failure` -> 100% Pass)    |
+-------------------------------------------------------------------------------+
```

```mermaid
flowchart TD
    subgraph TestTargets["CTest Targets (tests/*)"]
        T1["FileCoreTests<br/>(Scanner, Classifier, Renamer)"]
        T2["MediaCoreTests<br/>(NFO XML, Probe, Catalog)"]
        T3["ScraperCoreTests<br/>(TMDb/TVDb Fixtures, Meta-Scraper)"]
        T4["SyncCoreTests<br/>(MQTT Codec & Sync State Machine)"]
        T_NEW["Future Library Tests<br/>(tests/&lt;NewModule&gt;Tests/)"]
    end

    subgraph Seams["Offline Deterministic Mock Seams"]
        M1["MockFileSystem (Virtual Trees)"]
        M2["MockHttpClient (Recorded API Payloads)"]
        M3["MockTransport (Fragmented MQTT Streams)"]
    end

    TestTargets --> Seams
    Seams --> PASS["Zero Network/External Dependency / 100% Deterministic Pass"]
```

---

## 2. Test-Driven Bug Fixing (TDD)

When fixing any defect or regression in any module:
1. **Never write the fix first.**
2. **Step 1 (RED):** Write a targeted test that exposes and reproduces the bug. Confirm failure under `ctest`.
3. **Step 2 (GREEN):** Implement the minimal, MISRA/CERT-compliant fix.
4. **Step 3 (REFACTOR):** Confirm all tests pass with zero compiler warnings and zero compliance errors.

---

## 3. Repository Testing Conventions

1. **Automated CTest Suite:**
   - Execute all test suites via:
     ```bash
     ctest --test-dir build --output-on-failure
     ```
   - 100% of tests must pass with zero failures.
2. **Offline Deterministic Simulation Requirement:**
   - Unit tests must **never** require live internet access, external scraper APIs, or a live MQTT broker.
   - Use mock abstractions (`MockFileSystem`, `MockHttpClient`, `MockTransport`, in-memory SQLite) for end-to-end testing of scanners, scrapers, renamers, and MQTT sync engines.
3. **Specification & Wire Conformance:**
   - Verify byte ordering, variable-length encoding, XML escaping, and schemas against official specifications (MQTT v3.1.1, Kodi NFO XML, TMDb/TVDb JSON fixtures).
4. **Concurrency & Thread-Safety Validation:**
   - Multi-threaded components (task scheduler, scraper rate limiter, MQTT sync worker) must include multi-threaded stress tests verifying zero data races under ThreadSanitizer (`-fsanitize=thread`).
5. **Universal Seam Rule for Any Future Library:**
   - Any new library added under `libs/<NewModule>` must include a companion test directory under `tests/<NewModule>Tests/` with deterministic mock seams.

---

## 4. DO-178C-Inspired Verification (MC/DC, Fault Injection & Traceability)

Inspired by SQLite's TH3 testing methodology, Tier 1 Core parsers, validators, codecs, and state machines (`RelativePath`, `FileClassifier`, `XmlLite`, `NfoCodec`, `BuiltinMediaProbe`, `RenamerEngine`, `MqttCodec`) apply three DO-178C-inspired verification practices (without formal aerospace certification paperwork):

1. **MC/DC (Modified Condition/Decision Coverage):** Every atomic boolean sub-condition in compound guard decisions (`&&`, `||`) must be exercised by test vectors proving it independently flips the branch outcome (see [mcdc-verification](../skills/mcdc-verification/SKILL.md)).
2. **Systematic Fault Injection:** Multi-step I/O and network operations must be tested under injected failures (`MockFileSystem::setNextError`, `MockTransport::setConnected(false)`, `MockHttpClient` 0/429/500 responses) to prove deterministic rollback and zero resource leaks.
3. **Spec-to-Test Traceability & Zero Dead Branches:** Every wire/schema invariant documented under `docs/protocols/` must map to at least one deterministic test case; unreachable branches must be removed rather than left untested.
4. **Coverage Tooling:** Enable `-DENABLE_COVERAGE=ON` on GCC/Clang to audit branch and MC/DC coverage (`llvm-cov` / `gcov`).
