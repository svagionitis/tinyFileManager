# Fuzzing Phase 2 Implementation Plan — 6 New Fuzz Harnesses

## 1. Goal & Scope

Add 6 coverage-guided libFuzzer harnesses under [tests/fuzzing/](../tests/fuzzing/) covering the remaining untrusted-input parsers in Tier 1 Core, register them in [tests/fuzzing/CMakeLists.txt](../tests/fuzzing/CMakeLists.txt), [scripts/Run-Fuzzer.ps1](../scripts/Run-Fuzzer.ps1), and [scripts/run_fuzzer.sh](../scripts/run_fuzzer.sh), add minimal seed corpora/dictionaries, and lock deterministic PRNG regression tests in [tests/fuzzing/TestFuzzRegression.cpp](../tests/fuzzing/TestFuzzRegression.cpp).

Parent plan: [docs/fuzzing_expansion_plan.md](fuzzing_expansion_plan.md).

- **In scope:**
  1. 6 new `fuzz_*.cpp` harnesses (`fuzz_media_probe`, `fuzz_subtitle_archive`, `fuzz_subtitle_codec`, `fuzz_sync_state_db`, `fuzz_rename_journal`, `fuzz_http_utils`).
  2. Matching `ValidateSet` / `ALL_TARGETS` registration in both runner scripts and `tfm_add_fuzzer()` entries in `tests/fuzzing/CMakeLists.txt`.
  3. Minimal seed corpora and `.dict` files following Phase 1's `<short_name>` convention ([docs/fuzzing_phase1_corpus_dict_plan.md](fuzzing_phase1_corpus_dict_plan.md)).
  4. Deterministic PRNG regression tests for all 6 parsers in `TestFuzzRegression.cpp`.
- **Out of scope:**
  - Production parser modifications (unless a harness uncovers a real crash/bug, fixed via RED -> GREEN regression test).
  - Runner flags `-ArtifactDir`, `-Jobs`, `-MaxLen`, `-Merge`, `-ReportCoverage` (Phase 3).

---

## 2. Target Specifications

### ASCII Architecture

```text
+------------------------------------------------------------------------+
|                     Phase 2 New libFuzzer Harnesses                    |
|                                                                        |
|  fuzz_media_probe      --> MediaCore   :: BuiltinMediaProbe::probeBytes|
|  fuzz_subtitle_archive --> ScraperCore :: SubtitleArchive (ZIP framing)|
|  fuzz_subtitle_codec   --> MediaCore   :: SrtCodec::parseSrt/Timestamp |
|                          + ScraperCore :: normalizeSubtitleUtf8        |
|  fuzz_sync_state_db    --> SyncCore    :: SyncStateDb::parse           |
|  fuzz_rename_journal   --> FileCore    :: RenameJournalStore::parse    |
|  fuzz_http_utils       --> ScraperCore :: HttpClientUtils (URL/IP/SSRF)|
+------------------------------------------------------------------------+
```

### Mermaid Architecture

```mermaid
flowchart TD
    F1["fuzz_media_probe"] --> L1["MediaCore: BuiltinMediaProbe::probeBytes"]
    F2["fuzz_subtitle_archive"] --> L2["ScraperCore: sniffArchiveKind / listZipEntries / extractBestZipSub"]
    F3["fuzz_subtitle_codec"] --> L3["MediaCore: SrtCodec + ScraperCore: SubtitleEncoding"]
    F4["fuzz_sync_state_db"] --> L4["SyncCore: SyncStateDb::parse"]
    F5["fuzz_rename_journal"] --> L5["FileCore: RenameJournalStore::parse"]
    F6["fuzz_http_utils"] --> L6["ScraperCore: parseHttpUrl / resolveRedirectUrl / IP SSRF"]
```

---

## 3. Per-Harness Design Details

Every harness follows strict rules:
- `#include <cstddef>`, `#include <cstdint>`, `std::` prefixed types (strict IWYU).
- Zero Qt, zero filesystem I/O, zero network I/O.
- Early return when `data == nullptr` or `size > cap`.

### 3.1 `tests/fuzzing/fuzz_media_probe.cpp` (`MediaCore`)
- **Cap:** `BuiltinMediaProbe::kMaxProbeBytes` (`256 KiB`).
- **Calls:** `BuiltinMediaProbe::probeBytes(data, size, tech)`.
- **Seeds (`corpus/media_probe/`):** minimal synthetic MP4 `ftyp` header (`mp4_ftyp.bin`), minimal EBML/MKV header (`mkv_ebml.bin`).
- **Dict (`dict/media_probe.dict`):** `"ftyp"`, `"moov"`, `"trak"`, `"mdia"`, `"stsd"`, `"avc1"`, `"mp4a"`, `"\x1A\x45\xDF\xA3"`.

### 3.2 `tests/fuzzing/fuzz_subtitle_archive.cpp` (`ScraperCore`)
- **Cap:** `2 MiB`.
- **Calls:**
  - `sniffArchiveKind(raw)`
  - `listZipEntries(raw, entries)`
  - `extractBestZipSub(raw, query, 256U * 1024U, outText, &entryName)`
  - For each returned entry, verify `isSafeArchiveEntry(entry.name)` (invariant check).
- **Seeds (`corpus/subtitle_archive/`):** minimal stored PKZIP with one `.srt` entry (`stored_srt.zip`).
- **Dict (`dict/subtitle_archive.dict`):** `"PK\x03\x04"`, `"PK\x01\x02"`, `"PK\x05\x06"`, `".srt"`, `".ass"`, `".vtt"`, `"../"`.

### 3.3 `tests/fuzzing/fuzz_subtitle_codec.cpp` (`MediaCore` + `ScraperCore`)
- **Cap:** `256 KiB`.
- **Calls:**
  - `SrtCodec::parseTimestamp(view, outMs)`
  - `SrtCodec::parseSrt(view, cues)`
  - `detectSubtitleEncoding(view, SubtitleEncoding::Windows1252)`
  - `normalizeSubtitleUtf8(view, SubtitleEncoding::Auto, SubtitleEncoding::Windows1252)`
- **Seeds (`corpus/subtitle_codec/`):** valid UTF-8 `.srt` (`sample.srt`), CP1253 Greek sample (`cp1253.srt`).
- **Dict (`dict/subtitle_codec.dict`):** `" --> "`, `"\xEF\xBB\xBF"`, `"\r\n"`, `"00:00:01,000"`, `"\xFF\xFE"`, `"\xFE\xFF"`.

### 3.4 `tests/fuzzing/fuzz_sync_state_db.cpp` (`SyncCore`)
- **Cap:** `512 KiB`.
- **Calls:** `SyncStateDb::parse(vec, entries)` (copies `data..data+size` into `std::vector<std::uint8_t>`).
- **Round-trip invariant:** When `parse()` returns `SyncError::Ok`, re-serialize with `SyncStateDb::serialize(entries)` and re-parse without error.
- **Seeds (`corpus/sync_state_db/`):** valid 1-entry serialized manifest (`minimal.db`).
- **Dict (`dict/sync_state_db.dict`):** `"\t"`, `"\n"`, `"../"`, `"0000"`.

### 3.5 `tests/fuzzing/fuzz_rename_journal.cpp` (`FileCore`)
- **Cap:** `RenameJournal::kMaxJournalBytes` (`512 KiB`).
- **Calls:** `RenameJournalStore::parse(view, journal)`.
- **Round-trip invariant:** When `parse()` succeeds, verify `RenameJournalStore::serialize(journal)` parses cleanly.
- **Seeds (`corpus/rename_journal/`):** valid v1 journal JSON (`minimal.json`).
- **Dict (`dict/rename_journal.dict`):** `"version"`, `"createdEpochMs"`, `"moves"`, `"fromPath"`, `"toPath"`, `"../"`.

### 3.6 `tests/fuzzing/fuzz_http_utils.cpp` (`ScraperCore`)
- **Cap:** `64 KiB`.
- **Calls:**
  - `hasCrlfOrNul(view)`
  - `isSensitiveHeader(view)`
  - `parseHttpUrl(view, parsed)`
  - When `parseHttpUrl()` succeeds, call `resolveRedirectUrl(parsed, view, resolved)` and `isSameOrigin(parsed, parsed)`.
  - Call IP SSRF literal check helper in `HttpClientUtils.h` (verify exact function name before coding).
- **Seeds (`corpus/http_utils/`):** `https_url.txt`, `ipv6_url.txt`.
- **Dict (`dict/http_utils.dict`):** `"http://"`, `"https://"`, `"://"`, `"[::1]"`, `"127.0.0.1"`, `"169.254.169.254"`, `"@"`, `"\r\n"`, `"authorization"`, `"x-api-key"`.

---

## 4. Build & Script Registration

1. [tests/fuzzing/CMakeLists.txt](../tests/fuzzing/CMakeLists.txt): add 6 `tfm_add_fuzzer(...)` calls inside `if(TFM_ENABLE_FUZZING)`.
2. [scripts/Run-Fuzzer.ps1](../scripts/Run-Fuzzer.ps1): add all 6 names to `ValidateSet` and `$allTargets`.
3. [scripts/run_fuzzer.sh](../scripts/run_fuzzer.sh): add all 6 names to `ALL_TARGETS`.
4. [tests/fuzzing/TestFuzzRegression.cpp](../tests/fuzzing/TestFuzzRegression.cpp): add deterministic 64-round PRNG regression tests for each of the 6 new parser families so MSVC/non-fuzz CI covers them on every run.

---

## 5. Verifiable Implementation Steps

1. **Confirm exact symbol names in headers:**
   - Check remaining lines of `HttpClientUtils.h` and `SubtitleEncoding.h` for exact signatures.
   - *verify:* No mismatched function names before compiling.
2. **Create the 6 harness `.cpp` files and register them:**
   - Write all 6 harnesses, update `tests/fuzzing/CMakeLists.txt`, `scripts/Run-Fuzzer.ps1`, and `scripts/run_fuzzer.sh`.
   - *verify:* `.\scripts\Run-Fuzzer.ps1 -Target all -BuildOnly` succeeds with zero warnings across all 14 harnesses.
3. **Create seed corpora and `.dict` files:**
   - Add small synthesized seeds/dicts under `tests/fuzzing/corpus/<short>/` and `tests/fuzzing/dict/<short>.dict`.
   - *verify:* Each new harness logs `Dictionary: ...` and `seed corpus: files: >= 1`.
4. **Add deterministic PRNG regression tests:**
   - Add tests for all 6 parser families in `tests/fuzzing/TestFuzzRegression.cpp`.
   - *verify:* `TestFuzzRegression` in `build-vcpkg` builds cleanly and passes 100%.
5. **Smoke-fuzz all 6 new harnesses on Windows:**
   - Run each new harness for `5s` via `Run-Fuzzer.ps1`.
   - *verify:* Zero crashes, zero ASan errors, non-trivial coverage growth (`cov: > 10`).
6. **Compliance & regression gate:**
   - Run `verify_iwyu_cstdint.py --strict` on all new/modified `.cpp` files.
   - Run `verify_relative_paths.py --strict` on updated docs.
   - Run full `ctest --test-dir build-vcpkg -C RelWithDebInfo --output-on-failure`.
   - *verify:* Zero violations, 100% CTest pass.

---

## 6. Crash-Handling Note

Any crash found during Step 5 must be captured **before** modifying production code:
1. Save the minimal crashing input as a permanent test in `tests/*Tests/` or `TestFuzzRegression.cpp` (RED).
2. Fix the root cause minimally in the parser.
3. Re-run the failing harness and full CTest suite (GREEN).
