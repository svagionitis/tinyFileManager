# Fuzzing Phase 1 Implementation Plan — Corpus & Dictionary Wiring

## 1. Goal & Scope

Fix seed-corpus and dictionary discovery in [scripts/Run-Fuzzer.ps1](../scripts/Run-Fuzzer.ps1) and [scripts/run_fuzzer.sh](../scripts/run_fuzzer.sh), and add missing seed corpora and `.dict` files for the 4 newer libFuzzer harnesses so every existing harness starts with valid domain seeds and tokens.

Parent plan: [docs/fuzzing_expansion_plan.md](fuzzing_expansion_plan.md).

- **In scope:**
  1. Strip the `fuzz_` prefix when resolving `tests/fuzzing/corpus/<short_name>/` and `tests/fuzzing/dict/<short_name>.dict`.
  2. Add `-DictDir` (PowerShell) and `--dict-dir` (Bash) defaulting to `tests/fuzzing/dict`.
  3. Pass `-dict=<path>` to libFuzzer whenever the matching `.dict` file exists.
  4. Add minimal, synthesized seed corpora and `.dict` files for `xml_lite`, `sevenz_decode`, `zip_inflate`, and `peer_frame`.
- **Out of scope:**
  - New harnesses (Phase 2).
  - `-ArtifactDir`, `-Jobs`, `-MaxLen`, `-Merge`, `-ReportCoverage` (Phase 3).
  - Any changes to production C++ libraries or `tests/fuzzing/CMakeLists.txt`.

---

## 2. Current State vs Target State

### ASCII Diagram

```text
+----------------------------------------------------------------------+
|  BEFORE (Broken Lookup)                                              |
|  fuzz_scraper_json -> tests/fuzzing/corpus/fuzz_scraper_json/ (MISS) |
|                    -> dict not passed                         (MISS) |
+----------------------------------------------------------------------+
                                  |
                                  v
+----------------------------------------------------------------------+
|  AFTER (Prefix-Stripped Lookup + Full Coverage of 8 Targets)         |
|  shortName = target with leading "fuzz_" stripped                    |
|  fuzz_<shortName> -> -dict=tests/fuzzing/dict/<shortName>.dict       |
|                   -> tests/fuzzing/corpus/<shortName>/               |
|                                                                      |
|  Existing (4): mqtt_codec, nfo_parser, renamer_template, scraper_json|
|  New      (4): xml_lite, sevenz_decode, zip_inflate, peer_frame      |
+----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    T["Target: fuzz_scraper_json"] --> S["shortName: scraper_json"]
    S --> D["tests/fuzzing/dict/scraper_json.dict"]
    S --> C["tests/fuzzing/corpus/scraper_json/"]
    D -->|"exists -> -dict=..."| L["libFuzzer Invocation"]
    C -->|"exists -> positional arg"| L
```

---

## 3. Exact Runner Script Changes

### 3.1 [scripts/Run-Fuzzer.ps1](../scripts/Run-Fuzzer.ps1)
1. Add parameter:
   ```powershell
   [string]$DictDir = "tests\fuzzing\dict",
   ```
2. Replace the lookup block before `& $exe @runArgs`:
   ```powershell
   $shortName = $t -replace "^fuzz_", ""
   $runArgs = @("-max_total_time=$Seconds", "-print_final_stats=1")
   $dictFile = Join-Path $DictDir "$shortName.dict"
   if (Test-Path $dictFile) {
       $runArgs += "-dict=$dictFile"
   }
   $seedDir = Join-Path $CorpusDir $shortName
   if (Test-Path $seedDir) {
       $runArgs += $seedDir
   }
   ```
3. Fallback: if `$seedDir` does not exist but a user passes a legacy directory named `corpus/$t`, do not silently guess — rely on the canonical `shortName` layout matching the 4 existing directories.

### 3.2 [scripts/run_fuzzer.sh](../scripts/run_fuzzer.sh)
1. Add `DICT_DIR="tests/fuzzing/dict"`, `--dict-dir <dir>` option, and update `usage()`.
2. Replace the lookup block before `"${exe}" "${run_args[@]}"`:
   ```bash
   short_name="${t#fuzz_}"
   run_args=("-max_total_time=${SECONDS_LIMIT}" "-print_final_stats=1")
   dict_file="${DICT_DIR}/${short_name}.dict"
   if [[ -f "${dict_file}" ]]; then
       run_args+=("-dict=${dict_file}")
   fi
   seed_dir="${CORPUS_DIR}/${short_name}"
   if [[ -d "${seed_dir}" ]]; then
       run_args+=("${seed_dir}")
   fi
   ```

---

## 4. New Seed Corpora & Dictionaries

All seeds are synthesized, tiny (`< 1 KiB`), and match the exact style of existing `tests/fuzzing/dict/*.dict` files (one quoted token per line).

### 4.1 `xml_lite`
- `tests/fuzzing/corpus/xml_lite/basic.xml`: valid element with attribute, child, and text.
- `tests/fuzzing/corpus/xml_lite/bom_cdata.xml`: UTF-8 BOM, PI, comment, CDATA, and numeric ref (`&#x20AC;`).
- `tests/fuzzing/dict/xml_lite.dict`:
  - `"<?xml"`, `"?>"`, `"<!--"`, `"-->"`, `"<![CDATA["`, `"]]>"`, `"<!DOCTYPE"`, `"<!ENTITY"`, `"&amp;"`, `"&lt;"`, `"&gt;"`, `"&quot;"`, `"&apos;"`, `"&#"`, `"&#x"`, `"/>"`, `"</"`.

### 4.2 `sevenz_decode`
- `tests/fuzzing/corpus/sevenz_decode/copy_minimal.7z`: the 120-byte `Copy` `.7z` fixture from `TestSevenZDecode.cpp`.
- `tests/fuzzing/corpus/sevenz_decode/lzma2_minimal.7z`: the 123-byte `LZMA2` `.7z` fixture from `TestSevenZDecode.cpp`.
- `tests/fuzzing/dict/sevenz_decode.dict`:
  - `"7z\xBC\xAF\x27\x1C"`, `"\x01\x04\x06"`, `"\x07\x0B"`, `"\x08\x0D"`, `"\x05\x01\x11"`, `"\x21\x21\x01"`, `"\x23\x03\x01\x01"`, `"\x00\x00"`.

### 4.3 `zip_inflate`
- `tests/fuzzing/corpus/zip_inflate/stored.bin`: minimal stored final block (`01 02 00 FD FF 48 69`).
- `tests/fuzzing/corpus/zip_inflate/fixed_empty.bin`: minimal fixed-Huffman empty final block (`03 00`).
- `tests/fuzzing/corpus/zip_inflate/dynamic_srt.bin`: 213-byte dynamic-Huffman DEFLATE stream from `TestZipInflate.cpp`.
- `tests/fuzzing/dict/zip_inflate.dict`:
  - `"\x01\x00\x00\xFF\xFF"`, `"\x03\x00"`, `"\x00\x00\xFF\xFF"`, `"\xFF\xFF\xFF\xFF"`.

### 4.4 `peer_frame`
- `tests/fuzzing/corpus/peer_frame/minimal.bin`: minimal valid framed packet matching `PeerFrameCodec` header magic/version (verified against `libs/SyncCore/PeerFrameCodec.h` before creating).
- `tests/fuzzing/dict/peer_frame.dict`: `PeerFrameCodec` magic bytes, version bytes, and opcode tags.

---

## 5. Verifiable Implementation Steps

1. **Inspect `PeerFrameCodec` header constants:**
   - Read `libs/SyncCore/PeerFrameCodec.h` to get exact magic/version/opcode bytes.
   - *verify:* `peer_frame` seed matches the exact framing spec.
2. **Update runner scripts:**
   - Add `-DictDir`/`--dict-dir`, strip `fuzz_` prefix, and attach `-dict=` + seed dir in [scripts/Run-Fuzzer.ps1](../scripts/Run-Fuzzer.ps1) and [scripts/run_fuzzer.sh](../scripts/run_fuzzer.sh).
   - *verify:* PowerShell parser check returns `SYNTAX OK`.
3. **Create the 4 new seed corpora and 4 `.dict` files:**
   - Write files under `tests/fuzzing/corpus/{xml_lite,sevenz_decode,zip_inflate,peer_frame}/` and `tests/fuzzing/dict/{xml_lite,sevenz_decode,zip_inflate,peer_frame}.dict`.
   - *verify:* All 8 targets have matching `corpus/<short>/` and `dict/<short>.dict`.
4. **Verify live libFuzzer runs on Windows:**
   - Run `.\scripts\Run-Fuzzer.ps1 -Target fuzz_scraper_json -Seconds 3` and `.\scripts\Run-Fuzzer.ps1 -Target fuzz_zip_inflate -Seconds 3` (and spot-check `fuzz_xml_lite`, `fuzz_sevenz_decode`, `fuzz_peer_frame`).
   - *verify:* Log output shows `Dictionary: ... loaded` and `seed corpus: files: >= 1`, with exit code `0`.
5. **Run doc path check:**
   - `python .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --files docs/fuzzing_expansion_plan.md docs/fuzzing_phase1_corpus_dict_plan.md --strict`.
   - *verify:* `0` errors, `0` warnings.
