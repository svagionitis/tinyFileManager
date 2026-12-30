# Fuzzing Expansion Implementation Plan

## 1. Goal & Scope

Expand the existing libFuzzer setup across [tests/fuzzing/](../tests/fuzzing/), [scripts/Run-Fuzzer.ps1](../scripts/Run-Fuzzer.ps1), and [scripts/run_fuzzer.sh](../scripts/run_fuzzer.sh) so every untrusted-input parser in Tier 1 Core has coverage-guided fuzzing, wired seed corpora/dictionaries, clean crash-artifact handling, and optional `llvm-cov` branch coverage reporting.

- **In scope:**
  1. Fix existing corpus directory and `.dict` lookup in both runner scripts (`mqtt_codec`, `nfo_parser`, `renamer_template`, `scraper_json`).
  2. Add seed corpora and dictionaries for newer harnesses (`xml_lite`, `sevenz_decode`, `zip_inflate`, `peer_frame`).
  3. Add 6 new libFuzzer harnesses covering remaining untrusted parsers (`BuiltinMediaProbe`, `SubtitleArchive`, `SrtCodec`/`SubtitleEncoding`, `SyncStateDb`, `RenameJournalStore`, `HttpClientUtils`).
  4. Extend both runner scripts with `-ArtifactDir`/`--artifact-dir`, `-Jobs`/`--jobs`, `-MaxLen`/`--max-len`, corpus merge (`-merge=1`), and optional `-ReportCoverage`/`--coverage` (`llvm-cov`).
- **Out of scope:**
  - Changing production parser APIs or wire formats (`docs/protocols/` unchanged).
  - Fuzzing Tier 2 Qt adapters or Tier 3 UI layers.
  - Adding external fuzzing frameworks beyond Clang libFuzzer (already supported on Windows LLVM 23 and Linux).

---

## 2. Architecture

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|                    Cross-Platform Fuzzing Pipeline                    |
|                                                                       |
|  scripts/Run-Fuzzer.ps1 (Windows) | scripts/run_fuzzer.sh (Linux)     |
|     -Target/-Jobs/-MaxLen/-ArtifactDir/-Merge/-ReportCoverage         |
|                |                                                      |
|                v                                                      |
|  [build-fuzz: Clang + Ninja + RelWithDebInfo + -DTFM_ENABLE_FUZZING]  |
|     |-- Core libs: -fsanitize=fuzzer-no-link (coverage counters)      |
|     |-- Harnesses (8 existing + 6 new):                               |
|     |     WIN32:  -fsanitize=fuzzer,address (+ STL annot off, MT CRT) |
|     |     POSIX:  -fsanitize=fuzzer,address,undefined                 |
|                |                                                      |
|                +--> tests/fuzzing/corpus/<short_name>/  (seeds)       |
|                +--> tests/fuzzing/dict/<short_name>.dict (tokens)     |
|                +--> <artifact_dir>/<target>/            (crashes)     |
|                +--> llvm-profdata + llvm-cov report     (optional)    |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    CMD["Run-Fuzzer.ps1 / run_fuzzer.sh"] --> CFG["CMake Configure (Clang + Ninja + TFM_ENABLE_FUZZING=ON)"]
    CFG --> LIBS["Core Libs (-fsanitize=fuzzer-no-link)"]
    LIBS --> HARN["14 libFuzzer Harnesses"]
    SEED["tests/fuzzing/corpus/&lt;short_name&gt;/"] --> RUN["Execute Harness (-jobs, -max_len, -artifact_prefix)"]
    DICT["tests/fuzzing/dict/&lt;short_name&gt;.dict"] --> RUN
    HARN --> RUN
    RUN -->|Crash/Timeout| ART["&lt;artifact_dir&gt;/&lt;target&gt;/"]
    RUN -->|Optional -Merge| MERGE["Minimized Corpus (-merge=1)"]
    RUN -->|Optional Coverage| COV["llvm-profdata + llvm-cov report"]
```

---

## 3. Phase 1 — Fix Corpus & Dictionary Wiring

Detailed plan: [docs/fuzzing_phase1_corpus_dict_plan.md](fuzzing_phase1_corpus_dict_plan.md).

### Root Cause
Current runner scripts look for `tests/fuzzing/corpus/fuzz_<name>` and do not pass `-dict=...`, while the repository stores them without the `fuzz_` prefix:

- Existing corpora: `tests/fuzzing/corpus/{mqtt_codec,nfo_parser,renamer_template,scraper_json}/`
- Existing dictionaries: `tests/fuzzing/dict/{mqtt_codec,nfo_parser,renamer_template,scraper_json}.dict`

### Changes
1. Strip the `fuzz_` prefix when resolving both corpus and dictionary paths in [scripts/Run-Fuzzer.ps1](../scripts/Run-Fuzzer.ps1) and [scripts/run_fuzzer.sh](../scripts/run_fuzzer.sh):
   - `shortName = target.Replace("fuzz_", "")` (Bash: `${t#fuzz_}`).
   - Attach `${CORPUS_DIR}/${shortName}` when directory exists.
   - Attach `-dict=${DICT_DIR}/${shortName}.dict` when file exists.
2. Add minimal seed corpora and dictionaries for the 4 harnesses that currently lack them:
   - `xml_lite`: valid NFO snippet, BOM + CDATA, numeric entity ref; dict with `<!DOCTYPE`, `<!ENTITY`, `<![CDATA[`, `<?xml`, `&#x`.
   - `sevenz_decode`: small `Copy` + `LZMA2` `.7z` seeds; dict with `7z\xBC\xAF\x27\x1C`, header IDs (`\x01`, `\x04`, `\x05`, `\x06`, `\x07`, `\x08`, `\x11`).
   - `zip_inflate`: stored, fixed-Huffman, and dynamic-Huffman raw DEFLATE seeds.
   - `peer_frame`: valid framed packet seed + header magic dictionary bytes.

---

## 4. Phase 2 — Add 6 New Fuzz Harnesses

Detailed plan: [docs/fuzzing_phase2_harnesses_plan.md](fuzzing_phase2_harnesses_plan.md).

Register each target in [tests/fuzzing/CMakeLists.txt](../tests/fuzzing/CMakeLists.txt) via `tfm_add_fuzzer()`, add matching entries in both runner scripts, and add a deterministic PRNG regression test for each in [tests/fuzzing/TestFuzzRegression.cpp](../tests/fuzzing/TestFuzzRegression.cpp).

| Target | Library | Entry Points Exercised | Input Cap |
| :--- | :--- | :--- | :--- |
| `fuzz_media_probe` | `MediaCore` | `BuiltinMediaProbe::probeBytes()` (MP4, MKV, AVI, audio containers) | `2 MiB` |
| `fuzz_subtitle_archive` | `ScraperCore` | `sniffArchiveKind()`, `listZipEntries()`, `extractBestZipSub()` | `2 MiB` |
| `fuzz_subtitle_codec` | `MediaCore` + `ScraperCore` | `SrtCodec` parser + `normalizeSubtitleUtf8()` | `256 KiB` |
| `fuzz_sync_state_db` | `SyncCore` | `SyncStateDb::parse()` (untrusted MQTT/HTTP/TCP sync state) | `512 KiB` |
| `fuzz_rename_journal` | `FileCore` | `RenameJournalStore::parse()` (disk recovery journal) | `256 KiB` |
| `fuzz_http_utils` | `ScraperCore` | URL validation, header validation, `Retry-After` parser | `64 KiB` |

### Harness Design Invariants
- Zero Qt, strict IWYU (`<cstddef>`, `<cstdint>`, `std::` prefixed types).
- Early return on `data == nullptr` or `size > cap` to avoid OOM noise in libFuzzer.
- Never write to the filesystem or touch the network inside `LLVMFuzzerTestOneInput`.
- Assert no unhandled exceptions escape (all targets are `noexcept` or return error codes).

---

## 5. Phase 3 — Runner Script Ergonomics & Coverage Reports

Detailed plan: [docs/fuzzing_phase3_runner_coverage_plan.md](fuzzing_phase3_runner_coverage_plan.md).

Add matching flags to both [scripts/Run-Fuzzer.ps1](../scripts/Run-Fuzzer.ps1) and [scripts/run_fuzzer.sh](../scripts/run_fuzzer.sh):

| PowerShell Flag | Bash Flag | Default | libFuzzer Behavior |
| :--- | :--- | :--- | :--- |
| `-ArtifactDir <dir>` | `--artifact-dir <dir>` | `build-fuzz/artifacts` | Creates `<dir>/<target>/` and passes `-artifact_prefix=<dir>/<target>/` |
| `-Jobs <n>` | `--jobs <n>` | `1` | When `n > 1`, passes `-jobs=<n> -workers=<n>` |
| `-MaxLen <bytes>` | `--max-len <bytes>` | `0` (libFuzzer default) | When `> 0`, passes `-max_len=<bytes>` |
| `-Merge` | `--merge` | off | Runs `<exe> -merge=1 <out_corpus> <in_corpus>` to minimize seeds |
| `-ReportCoverage` | `--coverage` | off | Configures `-DENABLE_COVERAGE=ON` (separate `build-fuzz-cov` dir recommended), merges `.profraw` via `llvm-profdata`, prints `llvm-cov report` summary |
| `-DictDir <dir>` | `--dict-dir <dir>` | `tests/fuzzing/dict` | Auto-attaches `<dict_dir>/<short_name>.dict` |

### Notes for Coverage Reporting
- Keep `build-fuzz` (fast fuzzing, no `-fcoverage-mapping` overhead) separate from `build-fuzz-cov` (`-DENABLE_COVERAGE=ON`).
- On Windows, verify `llvm-profdata` and `llvm-cov` exist on `PATH` (shipped with LLVM 23) before running the report step.
- Set `LLVM_PROFILE_FILE=<build_dir>/profiles/<target>-%p.profraw` per run.

---

## 6. Verifiable Implementation Steps

1. **Fix corpus/dict resolution in runner scripts:**
   - Strip `fuzz_` prefix and auto-attach `.dict` files in [scripts/Run-Fuzzer.ps1](../scripts/Run-Fuzzer.ps1) and [scripts/run_fuzzer.sh](../scripts/run_fuzzer.sh).
   - *verify:* Run `.\scripts\Run-Fuzzer.ps1 -Target fuzz_scraper_json -Seconds 3` and confirm libFuzzer logs loading `tests/fuzzing/corpus/scraper_json` and `scraper_json.dict`.
2. **Add missing runner flags (`-ArtifactDir`, `-Jobs`, `-MaxLen`, `-Merge`):**
   - Implement flag parsing and libFuzzer argument wiring in both scripts.
   - *verify:* Run with `-Jobs 2 -MaxLen 16384 -ArtifactDir build-fuzz/artifacts -Seconds 3` with exit code `0` and no stray `crash-*` files in repo root.
3. **Add missing seed corpora & dictionaries:**
   - Create seeds/dicts for `xml_lite`, `sevenz_decode`, `zip_inflate`, and `peer_frame`.
   - *verify:* Confirm each target starts with non-zero initial corpus count (`corp: >1`).
4. **Implement and register the 6 new harnesses:**
   - Add `fuzz_media_probe.cpp`, `fuzz_subtitle_archive.cpp`, `fuzz_subtitle_codec.cpp`, `fuzz_sync_state_db.cpp`, `fuzz_rename_journal.cpp`, and `fuzz_http_utils.cpp`.
   - Register in [tests/fuzzing/CMakeLists.txt](../tests/fuzzing/CMakeLists.txt) and both runner scripts.
   - Add deterministic PRNG seed tests in [tests/fuzzing/TestFuzzRegression.cpp](../tests/fuzzing/TestFuzzRegression.cpp).
   - *verify:* Build all 14 harnesses via `Run-Fuzzer.ps1 -Target all -BuildOnly` and run each for 5s; run `TestFuzzRegression` in `build-vcpkg`.
5. **Add optional `-ReportCoverage` / `--coverage` workflow:**
   - Wire `ENABLE_COVERAGE=ON`, `llvm-profdata merge`, and `llvm-cov report` in both scripts.
   - *verify:* Generate a branch/line coverage summary table for `fuzz_zip_inflate` and `fuzz_xml_lite`.
6. **Compliance & regression gate:**
   - Run `python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files tests/fuzzing/*.cpp --strict`.
   - Run `python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --files docs/fuzzing_expansion_plan.md --strict`.
   - Run full CTest suite (`build-vcpkg`) and Linux `./scripts/ci_sanitize_runner.sh all`.
   - *verify:* Zero warnings, zero violations, 100% CTest pass.

---

## 7. Risk & Maintenance Notes

- **Crash triage:** Commit any discovered crash reproducer as a permanent minimal regression test in the matching `tests/*Tests/` suite and/or `tests/fuzzing/TestFuzzRegression.cpp` before fixing the parser bug (RED -> GREEN).
- **Windows vs Linux:** Native Windows runs `-fsanitize=fuzzer,address` (`MultiThreaded` CRT, STL ASan annotations disabled); Linux runs full `-fsanitize=fuzzer,address,undefined`. Always treat Linux UBSan runs as authoritative for signed-overflow/shift/alignment checks.
- **Seed hygiene:** Keep committed seed files small (`< 4 KiB` each) and license-clean (synthesized fixtures only, never copyrighted media files).
