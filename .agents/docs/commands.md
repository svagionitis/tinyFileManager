# Common Build, Test & Verification Commands

Single-file reference for building, testing, and auditing `tinyFileManager` on Windows and Linux.

---

## Build

### Windows (PowerShell)
```powershell
# Full Release build
.\scripts\Build.ps1

# Fast iteration build (RelWithDebInfo) for a single target + tests
.\scripts\Build.ps1 -Config RelWithDebInfo -Target FileCore -RunTests

# Clean reconfigure in Debug
.\scripts\Build.ps1 -Config Debug -Clean -Reconfigure
```

### Linux / macOS / WSL (Bash)
```bash
# Full build via helper script
./scripts/build.sh

# Direct CMake with compile_commands.json (for clang-tidy)
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_EXPORT_COMPILE_COMMANDS=ON

# Token-efficient build (prints logs only on failure)
cmake --build build --target <Target> >/dev/null 2>&1 || cmake --build build --target <Target>
```

---

## Testing

```bash
# Run all tests
ctest --test-dir build --output-on-failure

# Run matching test suites by regex
ctest --test-dir build -R "FileCore|MediaCore|ScraperCore|SyncCore" --output-on-failure

# Windows multi-config CTest
ctest --test-dir build -C RelWithDebInfo -R "SyncCore" --output-on-failure

# Run a single GTest case directly
./build/tests/Test<Module> --gtest_filter="SuiteName.TestName*"
```

---

## Sanitizers & Static Analysis

```bash
# Local CI sanitizer suites (Linux/WSL, uses sanitizers/*.supp)
./scripts/ci_sanitize_runner.sh asan
./scripts/ci_sanitize_runner.sh ubsan
./scripts/ci_sanitize_runner.sh tsan
./scripts/ci_sanitize_runner.sh all

# clang-tidy on specific changed files (requires compile_commands.json)
clang-tidy -p build libs/<Module>/<File>.cpp
```

---

## Compliance & Documentation Audits

```bash
# IWYU & <cstdint> std:: qualification check
python3 scripts/verify_iwyu_cstdint.py --files libs/<Module>/<File>.h libs/<Module>/<File>.cpp --strict

# Function length (< 30 char names / size checks) & type conversions
python3 scripts/verify_function_lengths.py libs/<Module>
python3 scripts/verify_type_conversions.py libs/<Module>

# Relative paths check across docs and headers
python3 scripts/verify_relative_doc_paths.py --strict
python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --files <doc.md> --strict
```
