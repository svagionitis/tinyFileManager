# Phase 7 Implementation Plan — Fuzzing, Security Hardening & Packaging

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Previous phase: [phase6_implementation_plan.md](phase6_implementation_plan.md)

## 1. Objective & Exit Criteria

Phase 7 completes production readiness for `tinyFileManager` across three pillars:
1. **Continuous Fuzzing & Deterministic Seed Regression (`tests/fuzzing/`):** libFuzzer harnesses (`fuzz_nfo_parser`, `fuzz_mqtt_codec`, `fuzz_scraper_json`, `fuzz_renamer_template`, plus `fuzz_peer_frame`) with curated seed corpora, fuzzing dictionaries, and a cross-platform `TestFuzzRegression` CTest target that replays every seed + adversarial corpus input on MSVC, GCC, and Clang.
2. **Repository-Wide Security Hardening Audit (`docs/security_audit.md`):** Systematic verification of untrusted-input bounds, recursion limits, integer-overflow guards, path-traversal defenses, credential redaction, zero-`std::regex` enforcement, and `noexcept` zero-heap fast paths across all Tier 1–3 modules.
3. **Cross-Platform Install & CPack Packaging (`cmake/Packaging.cmake`):** Reproducible binary packaging (`ZIP`/NSIS on Windows, `TGZ`/`DEB` on Linux) installing `tfm-cli`, `tfm-tui`, optional `tfm-gui`, and `LICENSE`.

**Phase 7 is complete only when all exit gates pass:**
1. All libFuzzer harnesses compile under Clang `-DTFM_ENABLE_FUZZING=ON` (`-fsanitize=fuzzer,address,undefined`) and match `.github/workflows/fuzzing.yml`.
2. `TestFuzzRegression` builds and passes 100% under MSVC 2022 (`RelWithDebInfo`, `/W4 /WX`) and Linux GCC/Clang, replaying all seed corpora + malformed/boundary payloads with zero crashes or hangs.
3. `docs/security_audit.md` documents verified security controls, static audit results, and any residual risks.
4. `cpack --config build/CPackConfig.cmake -G ZIP` produces a valid distributable archive containing `tfm-cli`, `tfm-tui`, optional `tfm-gui`, and `LICENSE`.
5. Full CTest suite (Phases 0–7) and all static audits (`verify_iwyu_cstdint.py --strict libs apps tests`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`) pass with exit code `0`.

---

## 2. Fuzzing & Packaging Architecture

### ASCII Diagram: Fuzzing, Regression & Packaging Pipeline

```
+-------------------------------------------------------------------------------+
|                 PHASE 7: FUZZING, SECURITY AUDIT & PACKAGING                  |
|                                                                               |
|   [Untrusted Input Surfaces]                                                  |
|     NfoCodec (XML) | MqttCodec / PeerFrameCodec | JsonLite | RenamerEngine    |
|            │                                                                  |
|            ├──────────────────────────────┐                                   |
|            ▼                              ▼                                   |
|   [Clang libFuzzer Targets]      [TestFuzzRegression (CTest, All OS)]         |
|     fuzz_nfo_parser                Replays tests/fuzzing/corpus/**            |
|     fuzz_mqtt_codec                + crafted adversarial vectors              |
|     fuzz_scraper_json              under MSVC / GCC / Clang                   |
|     fuzz_renamer_template                                                     |
|     fuzz_peer_frame                                                           |
|                                                                               |
|   [Security Audit & CPack]                                                    |
|     docs/security_audit.md   |   cmake/Packaging.cmake -> ZIP / TGZ / DEB     |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Phase 7 Verification Flow

```mermaid
flowchart TD
    CORPUS["tests/fuzzing/corpus/* &amp; dict/*"] --> REG["TestFuzzRegression (CTest)<br/>MSVC + GCC + Clang"]
    CORPUS --> LIBF["libFuzzer Harnesses (Clang CI)<br/>fuzz_nfo_parser, fuzz_mqtt_codec,<br/>fuzz_scraper_json, fuzz_renamer_template"]
    AUDIT["Security Audit<br/>(docs/security_audit.md)"] --> GATE["Full CTest + Static Audits"]
    PKG["cmake/Packaging.cmake<br/>(Install + CPack ZIP/TGZ/DEB)"] --> GATE
    REG --> GATE
    LIBF --> GATE
```

---

## 3. Deliverables & Exact File List

| Step | Files | Verification |
| :--- | :--- | :--- |
| **7.1** | `tests/fuzzing/fuzz_nfo_parser.cpp`, `fuzz_mqtt_codec.cpp`, `fuzz_scraper_json.cpp`, `fuzz_renamer_template.cpp`, `fuzz_peer_frame.cpp` | Compiles cleanly; matches `fuzzing.yml` target names |
| **7.2** | `tests/fuzzing/corpus/{nfo_parser,mqtt_codec,scraper_json,renamer_template}/*` + `tests/fuzzing/dict/*.dict` | Seed corpora + libFuzzer dictionaries present and valid |
| **7.3** | `tests/fuzzing/TestFuzzRegression.cpp`, `tests/fuzzing/CMakeLists.txt` + `tests/CMakeLists.txt` | `ctest -R TestFuzzRegression` passes 100% on MSVC & Linux |
| **7.4** | `docs/security_audit.md` | Zero unresolved High/Critical findings; relative paths verified |
| **7.5** | `cmake/Packaging.cmake` + root `CMakeLists.txt` (`install` + `CPack`) | `cpack -G ZIP` builds valid package cleanly |

---

## 4. Detailed Step-by-Step Plan (Verifiable Goals)

### Step 7.1 — libFuzzer Harnesses (`tests/fuzzing/`)
- Implement `extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)` for:
  - **`fuzz_nfo_parser.cpp`**: feeds raw bytes to `NfoCodec::parseMovieNfo`, `parseTvShowNfo`, `parseEpisodeNfo`, `parseArtistNfo`, and `parseAlbumNfo`.
  - **`fuzz_mqtt_codec.cpp`**: feeds raw bytes to `MqttCodec::decodeHeader`, `decodePublish`, `decodeConnAck`, `decodePubAck`, and `decodeSubAck` (asserts zero crashes/UB).
  - **`fuzz_scraper_json.cpp`**: feeds raw bytes to `JsonLite::parse` (verifies depth cap `64` and size cap).
  - **`fuzz_renamer_template.cpp`**: feeds raw bytes to `RenamerEngine::renderTemplate` and `sanitizeSegment` + `RelativePath::create`.
  - **`fuzz_peer_frame.cpp`**: feeds raw bytes to `PeerFrameCodec::decodeHeader` and `computeCrc32`.
- **Verify:** Each harness uses strict `<cstdint>`/`<cstddef>` IWYU includes and builds cleanly behind `if(TFM_ENABLE_FUZZING)`.

### Step 7.2 — Seed Corpora & Dictionaries (`tests/fuzzing/corpus/`, `tests/fuzzing/dict/`)
- Add curated minimal valid + boundary seed files for `nfo_parser`, `mqtt_codec`, `scraper_json`, and `renamer_template`.
- Add libFuzzer dictionaries (`nfo_parser.dict`, `mqtt_codec.dict`, `scraper_json.dict`, `renamer_template.dict`) to guide structure-aware fuzz mutations.
- **Verify:** All 4 corpus directories and 4 dictionary files referenced in `.github/workflows/fuzzing.yml` exist on disk.

### Step 7.3 — Cross-Platform `TestFuzzRegression` (CTest)
- **`tests/fuzzing/TestFuzzRegression.cpp`**:
  - Runs on every compiler (MSVC, GCC, Clang) as part of standard CTest (`ctest -R TestFuzzRegression`).
  - Replays all seed corpus files + deterministic adversarial stress inputs (deeply nested XML/JSON, 5-byte MQTT remaining-length overflow, NUL-byte/traversal renamer templates, truncated/corrupt `PeerFrameCodec` headers, and oversized payloads).
- **Verify:** `ctest --test-dir build -C RelWithDebInfo -R TestFuzzRegression --output-on-failure` passes 100%.

### Step 7.4 — Repository Security Hardening Audit (`docs/security_audit.md`)
- Audit all network/parser/filesystem boundaries (`FileCore`, `MediaCore`, `ScraperCore`, `SyncCore`, `CliCore`, `TuiCore`, `FileManagerQt`):
  - Confirm zero `std::regex` usage in `libs/` and `apps/`.
  - Confirm explicit recursion depth caps in `XmlLite`, `JsonLite`, `BuiltinMediaProbe`, `FileScanner`, `LocalFolderSyncChannel`, `SyncEngine`.
  - Confirm path-traversal rejection (`RelativePath::create`) on all untrusted sync manifests and rename targets.
  - Confirm credential redaction (`ApiKey`, `HttpSyncChannel::authHeader`, `MqttConnectOpts::password`).
  - Confirm `noexcept` zero-heap invariants (`FileClassifier`, `ContentHasher`, `MqttCodec::decodeHeader`, `PeerFrameCodec::decodeHeader`).
- **Verify:** Document findings and command evidence in `docs/security_audit.md`.

### Step 7.5 — CMake Install Rules & CPack Packaging (`cmake/Packaging.cmake`)
- Add `cmake/Packaging.cmake` with `install(TARGETS ...)` for `tfm-cli`, `tfm-tui`, and optional `tfm-gui`, plus `install(FILES LICENSE README.md ...)`.
- Configure CPack (`CPACK_PACKAGE_NAME "tinyFileManager"`, `CPACK_PACKAGE_VERSION`, `CPACK_GENERATOR` defaults: `ZIP` on Windows, `TGZ;DEB` on Linux).
- Support `-DTFM_BUILD_APPS=OFF` in root `CMakeLists.txt` (default `ON`) so `.github/workflows/fuzzing.yml` disables app builds cleanly during fuzzing CI.
- **Verify:** Run `cpack --config build/CPackConfig.cmake -C RelWithDebInfo -G ZIP` and verify package creation; run full CTest suite + all static audits.
