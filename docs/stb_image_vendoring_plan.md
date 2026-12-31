# Vendored `stb_image.h` Implementation Plan

## 1. Goal & Scope

Vendor the single-header, dual-licensed (Public Domain / MIT) `stb_image.h` under `third_party/stb/` so `tfm-scraper-gui` live image previews work with zero external `stb` / `libstb-dev` package dependency, matching the vendoring pattern of [third_party/sqlite3/CMakeLists.txt](../third_party/sqlite3/CMakeLists.txt) and [third_party/lzmasdk/CMakeLists.txt](../third_party/lzmasdk/CMakeLists.txt).

Parent guide: [docs/dependency_vendoring_guide.md](dependency_vendoring_guide.md).

- **In scope:**
  1. Place pinned `stb_image.h`, `LICENSE.txt`, and `VERSION.txt` (URL + SHA-256) in `third_party/stb/`.
  2. Update [cmake/Dependencies.cmake](../cmake/Dependencies.cmake) to prefer `third_party/stb/stb_image.h` before falling back to `find_path(TFM_STB_IMAGE_INCLUDE_DIR ...)`.
  3. Remove `"stb"` from the `"sdl2"` feature in [vcpkg.json](../vcpkg.json) and `libstb-dev` from [scripts/install_deps_ubuntu.sh](../scripts/install_deps_ubuntu.sh).
  4. Verify `tfm-scraper-gui` builds cleanly with zero warnings (`/W4 /WX`, `-Wall -Wextra -Werror`) and `TFM_HAS_STB_IMAGE=ON`.
- **Out of scope:**
  - Vendoring any other `stb_*` headers.
  - Adding image decoding to Tier 1 Core libraries (`FileCore`, `MediaCore`, `ScraperCore`, `SyncCore`).

---

## 2. Architecture

### ASCII Diagram

```text
+----------------------------------------------------------------------+
|                stb_image.h Resolution in Dependencies.cmake          |
|                                                                      |
|  TFM_HAS_IMGUI_IMAGES = ON                                           |
|        |                                                             |
|        +--> EXISTS third_party/stb/stb_image.h ?                     |
|                |-- YES --> TFM_STB_IMAGE_INCLUDE_DIR = third_party/stb
|                |           TFM_HAS_STB_IMAGE = ON (zero ext deps)    |
|                |-- NO  --> find_path(stb/stb_image.h, stb_image.h)   |
|                            (graceful system/vcpkg fallback)          |
|                                                                      |
|  apps/scraper-imgui/CMakeLists.txt                                   |
|    --> SYSTEM PRIVATE include "${TFM_STB_IMAGE_INCLUDE_DIR}"         |
|    --> TFM_HAS_STB_IMAGE=1                                           |
+----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    IMG["TFM_HAS_IMGUI_IMAGES = ON"] --> CHK{"third_party/stb/stb_image.h exists?"}
    CHK -->|Yes| VEND["Use third_party/stb (TFM_HAS_STB_IMAGE=ON)"]
    CHK -->|No| SYS["find_path(stb/stb_image.h, stb_image.h)"]
    VEND & SYS --> APP["apps/scraper-imgui: SYSTEM PRIVATE include + TFM_HAS_STB_IMAGE=1"]
```

---

## 3. Exact File Changes

### 3.1 New Directory: `third_party/stb/`
- `third_party/stb/stb_image.h`: pinned copy from `nothings/stb` (or the already-installed vcpkg copy `stb@2024-07-29#1` for zero-drift provenance).
- `third_party/stb/LICENSE.txt`: Public Domain / MIT dual-license notice verbatim from `stb_image.h`.
- `third_party/stb/VERSION.txt`: upstream URL, commit/tag, and SHA-256 checksum.

### 3.2 [cmake/Dependencies.cmake](../cmake/Dependencies.cmake)
Replace lines 337–345:
```cmake
    if(TFM_HAS_IMGUI_IMAGES)
        set(_tfm_vendored_stb "${CMAKE_SOURCE_DIR}/third_party/stb")
        if(EXISTS "${_tfm_vendored_stb}/stb_image.h")
            set(TFM_STB_IMAGE_INCLUDE_DIR "${_tfm_vendored_stb}")
        else()
            find_path(TFM_STB_IMAGE_INCLUDE_DIR NAMES stb/stb_image.h stb_image.h)
        endif()
        if(TFM_STB_IMAGE_INCLUDE_DIR)
            set(TFM_HAS_STB_IMAGE ON)
            message(STATUS "ScraperImGui: TextureCache + stb_image previews enabled (${TFM_STB_IMAGE_INCLUDE_DIR})")
        else()
            set(TFM_HAS_STB_IMAGE OFF)
            message(STATUS "ScraperImGui: TextureCache enabled (stb_image.h not found; live preview decode disabled)")
        endif()
    endif()
```

### 3.3 [vcpkg.json](../vcpkg.json)
Remove `"stb"` from the `"sdl2"` feature dependencies and update its description back to `"SDL2 backend for the optional Dear ImGui scraper frontend (tfm-scraper-gui)"`.

### 3.4 [scripts/install_deps_ubuntu.sh](../scripts/install_deps_ubuntu.sh)
Remove `libstb-dev` from `--sdl2` (`APT_PKGS+=(libsdl2-dev)`) and its usage help line.

### 3.5 [apps/scraper-imgui/main.cpp](../apps/scraper-imgui/main.cpp)
No code change required — already uses:
```cpp
#if defined(__has_include) && __has_include(<stb/stb_image.h>)
#include <stb/stb_image.h>
#else
#include <stb_image.h>
#endif
```
With `third_party/stb` added as a `SYSTEM PRIVATE` include directory, `#include <stb_image.h>` resolves cleanly on both Windows and Linux with third-party warnings suppressed.

---

## 4. Verifiable Implementation Steps

1. **Vendor `stb_image.h`:**
   - Copy `stb_image.h` (pinned upstream or `vcpkg` `stb@2024-07-29#1`), write `LICENSE.txt` and `VERSION.txt` with SHA-256.
   - *verify:* `third_party/stb/stb_image.h`, `LICENSE.txt`, and `VERSION.txt` exist.
2. **Update CMake resolution:**
   - Edit [cmake/Dependencies.cmake](../cmake/Dependencies.cmake) to prefer `third_party/stb`.
   - *verify:* Configure logs `ScraperImGui: TextureCache + stb_image previews enabled (.../third_party/stb)`.
3. **Remove external `stb` package references:**
   - Edit [vcpkg.json](../vcpkg.json) and [scripts/install_deps_ubuntu.sh](../scripts/install_deps_ubuntu.sh).
   - *verify:* `python -m json.tool vcpkg.json` exits `0`.
4. **Build & regression verification:**
   - Rebuild `tfm-scraper-gui` in `build-vcpkg` (`RelWithDebInfo`, `/W4 /WX`).
   - Run `ctest --test-dir build-vcpkg -C RelWithDebInfo -R "ScraperImGui|ThemeImagePolicy" --output-on-failure`.
   - *verify:* Zero compiler warnings, exit code `0`, all tests pass.
5. **Doc link verification:**
   - Run `python .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --files docs/dependency_vendoring_guide.md docs/stb_image_vendoring_plan.md --strict`.
   - *verify:* `0` errors, `0` warnings.
