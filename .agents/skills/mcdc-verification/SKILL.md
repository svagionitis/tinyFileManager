---
name: mcdc-verification
description: >-
  Use this skill to design DO-178C-inspired MC/DC (Modified Condition/Decision Coverage), systematic fault-injection tests, and spec-to-test traceability for Tier 1 Core parsers, validators, and state machines.
---

# DO-178C-Inspired MC/DC & Fault-Injection Verification

Inspired by SQLite's TH3 testing methodology, this skill applies the high-value **verification practices** of **DO-178C Level A** (structural MC/DC coverage, systematic I/O/network fault injection, and requirement-to-test traceability) to Tier 1 Core libraries (`libs/FileCore`, `libs/MediaCore`, `libs/ScraperCore`, `libs/SyncCore`) without formal aerospace certification paperwork.

---

## 1. Verification Architecture

### ASCII Diagram: DO-178C-Inspired Verification Loop

```
+-------------------------------------------------------------------------------+
|                 DO-178C-INSPIRED CORE VERIFICATION PIPELINE                   |
|                                                                               |
|   Specification Invariant (docs/protocols/*.md, Value Object Contracts)       |
|         │                                                                     |
|         ├── [1. MC/DC Condition Matrix]                                       |
|         │     Every atomic boolean condition independently flips decision     |
|         │     (A && B -> TT, TF, FT; A || B -> FF, TF, FT)                    |
|         │                                                                     |
|         ├── [2. Systematic Fault Injection]                                   |
|         │     Inject failures at every MockFileSystem / MockTransport /       |
|         │     MockHttpClient call site -> prove rollback & zero leaks         |
|         │                                                                     |
|         ├── [3. Traceability & Zero Dead Branches]                            |
|         │     Map spec requirement IDs to test names; remove unreachable code |
|         │                                                                     |
|         ▼                                                                     |
|   Coverage Gate (llvm-cov / gcov: 100% branch & MC/DC on critical Core paths) |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: MC/DC & Fault-Injection Workflow

```mermaid
flowchart TD
    SPEC["Protocol / Domain Spec Invariant"] --> MCDC["1. Build MC/DC Independence Pairs<br/>(N+1 minimal vectors for N conditions)"]
    SPEC --> FAULT["2. Enumerate Fallible I/O Seams<br/>(MockFileSystem / MockTransport / MockHttpClient)"]
    MCDC --> TESTS["3. Author Deterministic GTest Cases"]
    FAULT --> TESTS
    TESTS --> COV["4. Run Coverage Build (-DENABLE_COVERAGE=ON)"]
    COV --> GATE{"100% Branch / MC/DC<br/>on Target Module?"}
    GATE -->|No| GAP["Inspect Uncovered Branch<br/>(Add Test or Remove Dead Code)"]
    GAP --> TESTS
    GATE -->|Yes| PASS["Verified (Traceable &amp; Fault-Resilient)"]
```

---

## 2. MC/DC Test Design Rules

For every compound decision in parsers, validators, codecs, and state machines (`RelativePath`, `FileClassifier`, `XmlLite`, `BuiltinMediaProbe`, `RenamerEngine`, `MqttCodec`):

1. **Independence Pairs:** For a decision with $N$ atomic boolean conditions, construct at least $N + 1$ test vectors where each condition $C_i$ is shown to independently toggle the overall decision outcome while all other conditions remain fixed.
   - Example: `if (a && b && c)` requires 4 vectors: `(T, T, T) -> T`, `(F, T, T) -> F`, `(T, F, T) -> F`, `(T, T, F) -> F`.
   - Example: `if (a || b)` requires 3 vectors: `(F, F) -> F`, `(T, F) -> T`, `(F, T) -> T`.
2. **Short-Circuit Awareness:** Order test vectors so short-circuit evaluation (`&&`, `||`) does not mask later conditions.
3. **Zero Untested Defensive Branches:** If a branch cannot be triggered by any valid or malformed input, either expose a seam to test it or remove the dead code.

---

## 3. Systematic Fault-Injection Rules

Inspired by SQLite's OOM and I/O fault simulation:
- **Filesystem (`MockFileSystem`):** Inject `FileError::IoError` / `PermissionDenied` on step $1, 2, \dots, k$ of multi-step operations (`RenamerEngine::applyPlan`, `LocalFileSystem::writeAtomic`) and assert clean rollback and zero orphaned temp files.
- **Network Streams (`MockTransport`):** Inject mid-packet disconnects and 1-byte fragmentation on every header/payload boundary in `MqttCodec` / `MqttClient`.
- **HTTP Scrapers (`MockHttpClient`):** Inject `statusCode = 0` (network fault), `429` (rate limit), `500`, and truncated JSON bodies.

---

## 4. Coverage Measurement Commands (Linux GCC/Clang)

```bash
# Configure with branch & MC/DC coverage (Clang 18+ supports -fcoverage-mcdc)
cmake -B build-cov -G Ninja \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_BUILD_TYPE=Debug \
    -DENABLE_COVERAGE=ON \
    -DTFM_ENABLE_QT=OFF \
    -DTFM_BUILD_TESTS=ON

cmake --build build-cov --parallel "$(nproc)"
LLVM_PROFILE_FILE="build-cov/tfm-%p.profraw" ctest --test-dir build-cov --output-on-failure

llvm-profdata merge -sparse build-cov/tfm-*.profraw -o build-cov/tfm.profdata
llvm-cov report build-cov/tests/FileCoreTests/TestFileCore \
    -instr-profile=build-cov/tfm.profdata \
    --show-branch-summary
```

---

## 5. Audit Checklist

- [ ] Every compound `if` in critical parsers/validators has MC/DC independence pairs in `tests/`.
- [ ] Every multi-step mutating operation has fault-injection tests proving rollback/cleanup.
- [ ] Every protocol/schema invariant in `docs/protocols/*.md` maps to at least one named GTest case.
- [ ] Zero unreachable or untested branches remain in audited Core translation units.
