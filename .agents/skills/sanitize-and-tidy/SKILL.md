---
name: sanitize-and-tidy
description: >-
  Use this skill to run clang-tidy static analysis against compile_commands.json and execute targeted Google Test suites under ASan, UBSan, or TSan with token-efficient build logging.
---

# Sanitize & Static Analysis Workflow

Use this skill to verify memory safety, undefined behavior, data races, and `clang-tidy` cleanliness on changed C++17 translation units before merging.

---

## 1. Static Analysis (`clang-tidy`)

1. Ensure `compile_commands.json` exists in the active build directory:
   ```bash
   cmake -B build -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
   ```
2. Run `clang-tidy` only on changed `.cpp` files to keep feedback fast:
   ```bash
   clang-tidy -p build libs/<Module>/<File>.cpp
   ```
3. Fix all MISRA/CERT, conversion, and lifetime diagnostics before running sanitizers.

---

## 2. Sanitizer Verification (ASan / UBSan / TSan)

Use the repository's CI sanitizer runner on Linux/WSL (`scripts/ci_sanitize_runner.sh`), which applies `sanitizers/{lsan,tsan,ubsan}.supp`:

```bash
# Run a single sanitizer suite (recommended during iteration)
./scripts/ci_sanitize_runner.sh asan
./scripts/ci_sanitize_runner.sh ubsan
./scripts/ci_sanitize_runner.sh tsan

# Run all sanitizer suites before final PR sign-off
./scripts/ci_sanitize_runner.sh all
```

### Targeted Test Execution (Fast Loop)

When iterating on a specific module, build and run only the affected GTest binary with `--gtest_filter` and suppress verbose build stdout on success:

```bash
# Linux/Ninja: print build logs only if compilation fails
cmake --build build_asan --target Test<Module> >/dev/null 2>&1 || cmake --build build_asan --target Test<Module>

# Run targeted tests
./build_asan/tests/Test<Module> --gtest_filter="SuiteName.TestPattern*"
```

On Windows PowerShell (`RelWithDebInfo` fast iteration):

```powershell
.\scripts\Build.ps1 -Config RelWithDebInfo -Target Test<Module>
ctest --test-dir build -C RelWithDebInfo -R "<Module>" --output-on-failure
```

---

## 3. Compliance Scripts Pass

Run the repository's static verification scripts on changed files:

```bash
python3 scripts/verify_iwyu_cstdint.py --files <changed_files> --strict
python3 scripts/verify_type_conversions.py --files <changed_files>
python3 scripts/verify_function_lengths.py --files <changed_files>
```
