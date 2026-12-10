# Cross-Platform Media Dependencies & Toolchain Provisioning (FFmpeg, GStreamer, Whisper) — Implementation Plan

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Related: [deduplication_step4_plan.md](deduplication_step4_plan.md), [live_subtitles_plan.md](live_subtitles_plan.md)

## 1. Objective

Make optional media backends (**FFmpeg**, **GStreamer**, and **whisper.cpp** — both C-API libraries and CLI executables + GGML models) effortless to provision, discover, build, and test on both **Windows (MSVC)** and **Ubuntu Linux (GCC/Clang)** while preserving `tinyFileManager`'s core guarantee: **default builds remain zero-extra-dependency**.

### Current Gaps Addressed
1. `cmake/Dependencies.cmake` currently requires `PkgConfig` for `TFM_ENABLE_FFMPEG` and `TFM_ENABLE_GSTREAMER`, which works on Ubuntu but breaks on Windows MSVC unless `pkg-config` is manually installed.
2. `TFM_ENABLE_WHISPER` calls `find_package(whisper CONFIG REQUIRED)`, but `whisper.cpp` is not in standard Ubuntu `apt` repositories and requires either `vcpkg` or a source build.
3. Runtime CLI fallbacks (`ffmpeg`, `gst-launch-1.0`, `whisper-cli`) and GGML Whisper models (`ggml-tiny.bin` / `ggml-base.bin`) have no automated cross-platform install/verification scripts.
4. On Windows, shared DLLs from `vcpkg` or GStreamer MSVC SDKs must be discoverable at test/app runtime to avoid `0xc0000135` (`STATUS_DLL_NOT_FOUND`).

---

## 2. Provisioning Strategy Matrix (Windows vs. Ubuntu)

| Dependency | Mode | Ubuntu Linux (`scripts/install_deps_ubuntu.sh`) | Windows MSVC (`scripts/Install-Deps.ps1`) | Source Fallback (Offline / Custom) |
| :--- | :--- | :--- | :--- | :--- |
| **FFmpeg** | **C-API (`TFM_ENABLE_FFMPEG`)** | `apt`: `libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libswresample-dev pkg-config` | `vcpkg` feature `ffmpeg` (auto-discovered via `PkgConfig` or `find_path`/`find_library`) | Prebuilt BtbN/Gyan dev SDK via `-DFFMPEG_ROOT=<dir>` |
| **FFmpeg** | **CLI (`ExternalFfmpegDecoder`)** | `apt`: `ffmpeg` | `winget install -e --id Gyan.FFmpeg` (or `vcpkg` `ffmpeg[ffmpeg]`) | Portable `ffmpeg.exe` on `PATH` or `--ffmpeg <path>` |
| **GStreamer** | **C-API (`TFM_ENABLE_GSTREAMER`)** | `apt`: `libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev gstreamer1.0-libav gstreamer1.0-plugins-{base,good,bad}` | Official GStreamer MSVC x86_64 dev+runtime MSI (`GSTREAMER_1_0_ROOT_MSVC_X86_64`) or `vcpkg` feature `gstreamer` | `-DGSTREAMER_ROOT=<dir>` direct `find_path`/`find_library` |
| **GStreamer** | **CLI (`ExternalGStreamerDecoder`)** | `apt`: `gstreamer1.0-tools` (`gst-launch-1.0`) | Included in GStreamer MSVC runtime MSI (`bin/gst-launch-1.0.exe`) | `--gst-launch <path>` |
| **Whisper** | **C-API (`TFM_ENABLE_WHISPER`)** | Built from pinned `whisper.cpp` release via CMake `FetchContent` (`-DTFM_FETCH_WHISPER=ON`, static link, ~20s) or `install_deps_ubuntu.sh --whisper` | Built from pinned `whisper.cpp` release via CMake `FetchContent` (`-DTFM_FETCH_WHISPER=ON`, static link) or `vcpkg` feature `whisper` | `-DFETCHCONTENT_SOURCE_DIR_WHISPER=<local_dir>` (100% offline) |
| **Whisper** | **CLI (`ExternalWhisperGenerator`)** | Built alongside `whisper.cpp` (`-DWHISPER_BUILD_EXAMPLES=ON` -> `whisper-cli`) | Built alongside `whisper.cpp` (`whisper-cli.exe`) | `--whisper-bin <path>` |
| **Whisper Models** | **GGML `.bin` files** | SHA-256 verified download to `~/.local/share/tinyFileManager/models/` | SHA-256 verified download to `%LOCALAPPDATA%\tinyFileManager\models\` | User-supplied `--model <path>` |
| **SQLite3** | **Catalog v3 (`TFM_HAS_SQLITE3`)** | `apt`: `libsqlite3-dev` | `vcpkg` feature `sqlite3` or drop amalgamation into `third_party/sqlite3/` | Vendored `third_party/sqlite3/sqlite3.{c,h}` |

---

## 3. Architecture & Resolution Flow

### ASCII Diagram: 3-Tier CMake Dependency Resolution

```text
+-------------------------------------------------------------------------------+
|         CROSS-PLATFORM DEPENDENCY RESOLUTION (cmake/Dependencies.cmake)       |
|                                                                               |
|  Option Enabled: TFM_ENABLE_FFMPEG / TFM_ENABLE_GSTREAMER / TFM_ENABLE_WHISPER|
|        |                                                                      |
|        v                                                                      |
|  [Tier A: Native Package Config / PkgConfig]                                  |
|   • Linux (apt): pkg_check_modules(libav*, gstreamer-1.0)                     |
|   • vcpkg / installed CMake config: find_package(whisper CONFIG QUIET)        |
|        | (if not found on Windows MSVC)                                       |
|        v                                                                      |
|  [Tier B: Direct SDK / Prefix Discovery (Zero PkgConfig Required)]            |
|   • FFmpeg: find_path(libavformat/avformat.h) + find_library(avformat...)     |
|     searching FFMPEG_ROOT, CMAKE_PREFIX_PATH, vcpkg installed dir             |
|   • GStreamer: search GSTREAMER_1_0_ROOT_MSVC_X86_64 / GSTREAMER_ROOT         |
|     for gst/gst.h, gst/app/gstappsink.h, glib.h + libgstreamer-1.0/gstapp     |
|        | (for Whisper if not installed)                                       |
|        v                                                                      |
|  [Tier C: Pinned FetchContent Source Build (-DTFM_FETCH_WHISPER=ON)]          |
|   • Downloads pinned whisper.cpp tag with SHA-256 verification (URL_HASH)     |
|   • Static library (BUILD_SHARED_LIBS=OFF), tests disabled, SYSTEM includes   |
|   • Works identically on Windows MSVC and Ubuntu GCC/Clang (0 external deps)  |
|        |                                                                      |
|        v                                                                      |
|  [Normalized Imported Targets -> libs/MediaCore/CMakeLists.txt]               |
|   • TFM::FFmpeg   (INTERFACE IMPORTED, SYSTEM includes)                       |
|   • TFM::GStreamer (INTERFACE IMPORTED, SYSTEM includes)                      |
|   • TFM::Whisper  (INTERFACE IMPORTED, SYSTEM includes)                       |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Developer & CI Provisioning Workflow

```mermaid
flowchart TD
    DEV["Developer / CI Machine"] --> OS{"Host OS?"}

    OS -->|Ubuntu Linux| U1["./scripts/install_deps_ubuntu.sh --ffmpeg --gstreamer --whisper --model base"]
    U1 --> U2["apt-get: ffmpeg, gstreamer, sqlite3, pkg-config"]
    U1 --> U3["Build & install pinned whisper.cpp + download SHA-256 verified ggml-base.bin"]

    OS -->|Windows MSVC| W1[".\\scripts\\Install-Deps.ps1 -Ffmpeg -GStreamer -Whisper -Model base"]
    W1 --> W2["vcpkg manifest features OR winget (Gyan.FFmpeg, GStreamer MSI)"]
    W1 --> W3["Build whisper.cpp via CMake FetchContent + download SHA-256 verified ggml-base.bin"]

    U2 & U3 & W2 & W3 --> CMAKE["cmake -B build -DTFM_ENABLE_FFMPEG=ON -DTFM_ENABLE_GSTREAMER=ON -DTFM_ENABLE_WHISPER=ON"]
    CMAKE --> VERIFY["ctest + tfm-cli doctor (Verify Native Libs, CLIs & Models)"]
```

---

## 4. Detailed File-by-File Design

### 4.1 `vcpkg.json` (Feature-Based Opt-In Manifest)
Keep default `dependencies` minimal (`["gtest"]`) and add opt-in `"features"` so Windows/Linux `vcpkg` users can enable exactly what they need via `-DVCPKG_MANIFEST_FEATURES="sqlite3;ffmpeg;whisper"`:
```json
{
    "name": "tiny-file-manager",
    "version-string": "0.1.0",
    "description": "Cross-platform C++17 file and media manager",
    "dependencies": ["gtest"],
    "features": {
        "sqlite3": { "description": "SQLite3 catalog store", "dependencies": ["sqlite3"] },
        "ffmpeg": { "description": "Native FFmpeg libav* decoder", "dependencies": ["ffmpeg"] },
        "gstreamer": { "description": "Native GStreamer appsink decoder", "dependencies": ["gstreamer"] },
        "whisper": { "description": "Native whisper.cpp ASR backend", "dependencies": ["whisper-cpp"] }
    }
}
```

### 4.2 `cmake/Dependencies.cmake` & `libs/MediaCore/CMakeLists.txt`
1. **Normalized `TFM::FFmpeg`, `TFM::GStreamer`, and `TFM::Whisper` targets:**
   - All three export `INTERFACE_INCLUDE_DIRECTORIES` as `SYSTEM` so upstream C headers never trigger `-Werror` / `/WX`.
   - `libs/MediaCore/CMakeLists.txt` links `TFM::FFmpeg`, `TFM::GStreamer`, and `TFM::Whisper` uniformly instead of `PkgConfig::*` directly.
2. **Windows-Friendly FFmpeg & GStreamer Resolution:**
   - Try `find_package(PkgConfig QUIET)` first.
   - If `PkgConfig` is absent or misses on Windows, fall back to `find_path` / `find_library` honoring `FFMPEG_ROOT`, `GSTREAMER_1_0_ROOT_MSVC_X86_64`, `GSTREAMER_ROOT`, and `CMAKE_PREFIX_PATH`.
   - On failure, emit a clear `FATAL_ERROR` message printing the exact `install_deps_ubuntu.sh` / `Install-Deps.ps1` command to fix it!
3. **Pinned `whisper.cpp` `FetchContent` (`-DTFM_FETCH_WHISPER=ON`, default `OFF`):**
   - Tries `find_package(whisper CONFIG QUIET)` first.
   - If not found and `TFM_FETCH_WHISPER=ON`: fetches pinned `whisper.cpp` release tarball with `URL_HASH SHA256=...` (or local `-DFETCHCONTENT_SOURCE_DIR_WHISPER=<dir>` for offline builds), sets `BUILD_SHARED_LIBS=OFF`, `WHISPER_BUILD_TESTS=OFF`, and optionally `WHISPER_BUILD_EXAMPLES=ON` (produces `whisper-cli` in the build tree!).
4. **Windows Runtime DLL Deployment Helper:**
   - When `WIN32` and `TFM_ENABLE_FFMPEG` or `TFM_ENABLE_GSTREAMER` is `ON`, add a CMake helper copying required runtime DLLs (`$<TARGET_RUNTIME_DLLS:...>`) next to built executables/tests on post-build so `ctest` passes out of the box without manual `PATH` edits.

### 4.3 Bootstrap Scripts (`scripts/`)
1. **`scripts/install_deps_ubuntu.sh`:**
   - Flags: `--all`, `--sqlite`, `--ffmpeg`, `--gstreamer`, `--whisper`, `--qt`, `--model <tiny|base|small>`, `--prefix <dir>` (default `~/.local`).
   - Uses `apt-get update && apt-get install -y` for system packages.
   - For `--whisper`: clones/downloads pinned `whisper.cpp` tarball, verifies SHA-256, builds `libwhisper` + `whisper-cli` with CMake/Ninja, installs into `--prefix` (and prints the `-DCMAKE_PREFIX_PATH=<prefix>` flag).
   - For `--model`: downloads pinned GGML model from Hugging Face into `~/.local/share/tinyFileManager/models/ggml-<tier>.bin` and verifies SHA-256 checksum before atomically moving into place.
2. **`scripts/Install-Deps.ps1`:**
   - Parameters: `-All`, `-Sqlite`, `-Ffmpeg`, `-GStreamer`, `-Whisper`, `-CliTools`, `-Model <none|tiny|base|small>`, `-VcpkgRoot <path>`, `-Prefix <path>`.
   - Detects `vcpkg` (`$env:VCPKG_ROOT` or `-VcpkgRoot`) and installs selected manifest features, OR uses `winget` for runtime CLI tools (`Gyan.FFmpeg`) and guides/verifies GStreamer MSVC SDK (`$env:GSTREAMER_1_0_ROOT_MSVC_X86_64`).
   - For `-Whisper`: downloads pinned `whisper.cpp` release tarball, verifies `Get-FileHash -Algorithm SHA256`, compiles with MSVC CMake into `-Prefix` (`whisper.lib` + `whisper-cli.exe`).
   - For `-Model`: downloads GGML model into `$env:LOCALAPPDATA\tinyFileManager\models\` with `Get-FileHash -Algorithm SHA256` verification.
3. **`scripts/Build.ps1` & `scripts/build.sh` Extensions:**
   - Add opt-in switches (`-EnableFfmpeg`, `-EnableGStreamer`, `-EnableWhisper`, `-FetchWhisper` in `Build.ps1`; `TFM_ENABLE_FFMPEG`, `TFM_ENABLE_GSTREAMER`, `TFM_ENABLE_WHISPER`, `TFM_FETCH_WHISPER` env vars in `build.sh`).

### 4.4 Runtime Diagnostic Command (`tfm-cli doctor`)
Add a zero-Qt read-only `tfm-cli doctor [--json]` command in `apps/cli` that reports:
- **Compiled-in C-API backends:** `TFM_HAS_SQLITE3`, `TFM_HAS_FFMPEG`, `TFM_HAS_GSTREAMER`, `TFM_HAS_WHISPER`.
- **Detected runtime CLI binaries:** `ffmpeg`, `gst-launch-1.0`, `whisper-cli` (via `findExecutableInPath()`).
- **Detected Whisper models:** checks `%LOCALAPPDATA%\tinyFileManager\models` (Windows) / `~/.local/share/tinyFileManager/models` (Linux).
- Gives users immediate, actionable install hints when a capability is missing.

---

## 5. Security & Reliability Invariants

- **Pinned Versions + SHA-256 Verification:** Every downloaded tarball (`whisper.cpp`) and model file (`ggml-*.bin`) must verify an explicit SHA-256 hash before extracting or saving.
- **No Unverified `curl | bash`:** Scripts never pipe remote scripts into a shell; all downloads go to a temp file, pass hash verification, and move atomically.
- **Zero Repo Pollution:** Models and source-built dependencies install to user cache/prefix directories (or git-ignored `build*/`), never committed to git.
- **Backward Compatibility:** Default `cmake -B build` (all `TFM_ENABLE_*=OFF`) stays 100% unchanged with zero new build requirements.

---

## 6. Verifiable Execution Steps (`Step -> verify: [check]`)

| Step | Goal & Deliverables | Verification Gate (`Step -> verify: [check]`) |
| :--- | :--- | :--- |
| **1. `vcpkg.json` & `cmake/Dependencies.cmake`** | Add opt-in features to `vcpkg.json`; normalize `TFM::FFmpeg`, `TFM::GStreamer`, `TFM::Whisper` in `cmake/Dependencies.cmake` with Windows `find_path`/`find_library` fallbacks, pinned `TFM_FETCH_WHISPER`, and `SYSTEM` includes; update `libs/MediaCore/CMakeLists.txt`. | Default build (`OFF`) passes 100% with zero warnings; `-DTFM_ENABLE_WHISPER=ON -DTFM_FETCH_WHISPER=ON` builds `NativeWhisperGenerator` cleanly on Windows MSVC & Linux. |
| **2. Cross-Platform Bootstrap Scripts** | Create `scripts/install_deps_ubuntu.sh` and `scripts/Install-Deps.ps1` (with `--dry-run` / `-WhatIf` syntax & SHA-256 verification), and add opt-in switches to `scripts/Build.ps1` and `scripts/build.sh`. | `bash -n scripts/install_deps_ubuntu.sh`, PowerShell parser syntax check on `Install-Deps.ps1` / `Build.ps1`, and `-WhatIf` dry-run pass cleanly. |
| **3. `tfm-cli doctor` Diagnostic** | Add `CliCommandKind::Doctor` in `apps/cli` reporting compiled-in C-API flags, detected CLI tools (`ffmpeg`, `gst-launch-1.0`, `whisper-cli`), and model directory status in text & `--json`. | Unit tests in `TestCliParser.cpp` and `TestCliApp.cpp` pass; zero Qt enforced. |
| **4. Full Regression & Compliance Gate** | Run full CTest (default build + enabled backend build where available), `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`. | 100% green across all builds and static compliance checks. |
