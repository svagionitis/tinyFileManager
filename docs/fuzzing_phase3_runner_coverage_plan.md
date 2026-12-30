# Fuzzing Phase 3 Implementation Plan — Runner Ergonomics & Coverage Reports

## 1. Goal & Scope

Add matching operational flags to [scripts/Run-Fuzzer.ps1](../scripts/Run-Fuzzer.ps1) and [scripts/run_fuzzer.sh](../scripts/run_fuzzer.sh) for crash artifact isolation, parallel fuzzing, input length tuning, corpus minimization (`-merge=1`), clean working-corpus separation (so generated SHA-1 files never pollute `tests/fuzzing/corpus/`), and optional `llvm-profdata` + `llvm-cov` coverage reports.

Parent plan: [docs/fuzzing_expansion_plan.md](fuzzing_expansion_plan.md).

- **In scope:**
  1. `-ArtifactDir` / `--artifact-dir` (`-artifact_prefix=<dir>/<target>/`) so `crash-*` / `timeout-*` files stay out of the repo root.
  2. `-WorkCorpusDir` / `--work-corpus-dir` (default `<build-dir>/corpus`) passed *before* the read-only seed directory so libFuzzer writes discovered SHA-1 inputs into the build directory instead of `tests/fuzzing/corpus/`.
  3. `-Jobs` / `--jobs` (`-jobs=<n> -workers=<n>`) for multi-core fuzzing.
  4. `-MaxLen` / `--max-len` (`-max_len=<bytes>`) for larger containers (`.7z`, `.zip`, MP4 headers).
  5. `-Merge` / `--merge` mode (`-merge=1 <out_dir> <in_dir>`) for corpus minimization.
  6. `-ReportCoverage` / `--coverage` mode using `-DENABLE_COVERAGE=ON`, `LLVM_PROFILE_FILE`, `llvm-profdata merge`, and `llvm-cov report` (in a separate default build dir `build-fuzz-cov` when unset).
- **Out of scope:**
  - Any changes to production C++ libraries or fuzz harness `.cpp` files.
  - Adding new harnesses (done in Phase 2: [docs/fuzzing_phase2_harnesses_plan.md](fuzzing_phase2_harnesses_plan.md)).

---

## 2. Runner Flow Architecture

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|              Run-Fuzzer.ps1 / run_fuzzer.sh Execution Flow            |
|                                                                       |
|  1. Parse flags (-Target, -Seconds, -Jobs, -MaxLen, -ArtifactDir,     |
|                  -WorkCorpusDir, -Merge, -ReportCoverage)             |
|  2. If -ReportCoverage: default BuildDir=build-fuzz-cov,              |
|                         pass -DENABLE_COVERAGE=ON, require            |
|                         llvm-profdata & llvm-cov                      |
|  3. Configure & build selected targets (Clang + Ninja)                |
|  4. For each target:                                                  |
|     - Create <ArtifactDir>/<target>/ and <WorkCorpusDir>/<short>/     |
|     - If -Merge: run <exe> -merge=1 <work_min> <work_dir> <seed_dir>  |
|     - Else: run <exe> -max_total_time=N -print_final_stats=1          |
|                       -artifact_prefix=<art>/ [-jobs=J -workers=J]    |
|                       [-max_len=M] [-dict=<dict>] <work_dir> <seed>   |
|     - If -ReportCoverage: merge .profraw -> .profdata, print          |
|                           llvm-cov report summary                     |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    START["Parse Flags"] --> COVCHK{"ReportCoverage?"}
    COVCHK -->|Yes| COVDIR["BuildDir = build-fuzz-cov, ENABLE_COVERAGE=ON"]
    COVCHK -->|No| DEFDIR["BuildDir = build-fuzz"]
    COVDIR & DEFDIR --> BUILD["CMake Configure & Build Targets"]
    BUILD --> LOOP["For Each Target"]
    LOOP --> DIRS["Create ArtifactDir & WorkCorpusDir"]
    DIRS --> MODE{"Merge Mode?"}
    MODE -->|Yes| MERGE["exe -merge=1 merged_dir work_dir seed_dir"]
    MODE -->|No| RUN["exe -artifact_prefix -dict work_dir seed_dir"]
    RUN --> REP{"ReportCoverage?"}
    REP -->|Yes| LLVM["llvm-profdata merge + llvm-cov report"]
    REP -->|No| DONE["Next Target / Exit"]
    MERGE & LLVM --> DONE
```

---

## 3. Exact Flag Matrix

| PowerShell (`Run-Fuzzer.ps1`) | Bash (`run_fuzzer.sh`) | Default | libFuzzer / Tool Behavior |
| :--- | :--- | :--- | :--- |
| `-ArtifactDir <dir>` | `--artifact-dir <dir>` | `<BuildDir>/artifacts` | Passes `-artifact_prefix=<dir>/<target>/` (trailing separator required by libFuzzer) |
| `-WorkCorpusDir <dir>` | `--work-corpus-dir <dir>` | `<BuildDir>/corpus` | Passed as **first** positional corpus dir so new SHA-1 files never pollute `tests/fuzzing/corpus/` |
| `-Jobs <int>` | `--jobs <int>` | `1` | When `> 1`, passes `-jobs=<n> -workers=<n>` |
| `-MaxLen <int>` | `--max-len <int>` | `0` | When `> 0`, passes `-max_len=<n>` |
| `-Merge` | `--merge` | off | Minimizes `<WorkCorpusDir>/<short>` + `<CorpusDir>/<short>` into `<WorkCorpusDir>/<short>-merged` via `-merge=1` |
| `-ReportCoverage` | `--coverage` | off | Configures `-DENABLE_COVERAGE=ON`, sets `LLVM_PROFILE_FILE`, runs `llvm-profdata merge` + `llvm-cov report` |

---

## 4. Implementation Details

### 4.1 Keeping `tests/fuzzing/corpus/` Clean
Passing `<workDir> <seedDir>` (in that exact order) makes libFuzzer read seeds from both directories while writing newly discovered units **only** to `<workDir>` (inside `build-fuzz/corpus/<short>/`).

### 4.2 Trailing Separator for `-artifact_prefix`
libFuzzer treats `-artifact_prefix` as a literal string prefix, not a directory path. Ensure a trailing `/` (or `\` on Windows) is appended after creating `<ArtifactDir>/<target>`.

### 4.3 Coverage Workflow (`-ReportCoverage` / `--coverage`)
1. Verify `llvm-profdata` and `llvm-cov` exist on `PATH` (confirmed present in `C:\Program Files\LLVM\bin\` on this Windows host).
2. If `-BuildDir` was not explicitly overridden, switch default from `build-fuzz` to `build-fuzz-cov` and pass `-DENABLE_COVERAGE=ON`.
3. Before running target `$t`:
   - Create `<BuildDir>/profiles/`.
   - Set `LLVM_PROFILE_FILE=<BuildDir>/profiles/<t>-%p.profraw`.
4. After running target `$t` cleanly:
   - `llvm-profdata merge -sparse <profraw> -o <profdata>`
   - `llvm-cov report <exe> -instr-profile=<profdata>` (filtering to project sources under `libs/` so vendored C files do not drown out the summary).

### 4.4 Windows Compatibility Note
- `CMAKE_BUILD_TYPE=RelWithDebInfo` + `-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded` remains required on Windows to match `clang_rt.fuzzer-x86_64.lib`.
- Check during verification whether `-fcoverage-mcdc` + `-fsanitize=fuzzer-no-link` links cleanly under LLVM 23 on Windows (`build-fuzz-cov`).

---

## 5. Verifiable Implementation Steps

1. **Update [scripts/Run-Fuzzer.ps1](../scripts/Run-Fuzzer.ps1):**
   - Add `-ArtifactDir`, `-WorkCorpusDir`, `-Jobs`, `-MaxLen`, `-Merge`, `-ReportCoverage`.
   - Default `-BuildDir` to `build-fuzz-cov` when `-ReportCoverage` is set and `-BuildDir` wasn't explicitly passed.
   - *verify:* PowerShell AST parser check returns `SYNTAX OK`.
2. **Update [scripts/run_fuzzer.sh](../scripts/run_fuzzer.sh):**
   - Add matching `--artifact-dir`, `--work-corpus-dir`, `--jobs`, `--max-len`, `--merge`, `--coverage` flags and update `usage()`.
   - *verify:* Review all `case` branches and quoting for parity with `Run-Fuzzer.ps1`.
3. **Smoke-test ergonomics flags on Windows:**
   - Run `.\scripts\Run-Fuzzer.ps1 -Target fuzz_zip_inflate -Seconds 3 -Jobs 2 -MaxLen 16384`.
   - Run `.\scripts\Run-Fuzzer.ps1 -Target fuzz_zip_inflate -Merge`.
   - *verify:* Zero crashes, `tests/fuzzing/corpus/zip_inflate/` stays completely clean (zero new SHA-1 files), merged corpus written under `build-fuzz/corpus/zip_inflate-merged/`.
4. **Smoke-test `-ReportCoverage` on Windows:**
   - Run `.\scripts\Run-Fuzzer.ps1 -Target fuzz_zip_inflate -Seconds 3 -ReportCoverage`.
   - *verify:* `llvm-cov report` prints line/branch/region percentages for `ZipInflate.cpp` with exit code `0`.
5. **Doc link verification:**
   - Run `python .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --files docs/fuzzing_expansion_plan.md docs/fuzzing_phase3_runner_coverage_plan.md --strict`.
   - *verify:* `0` errors, `0` warnings.
