# Client Wiring Plan: `StillFrameGrabber` & `AspectRatioDetector` (`tfm-cli`, `tfm-gui`, `tfm-tui`)

> Related docs: [still_frame_grabber_plan.md](still_frame_grabber_plan.md) | [visual_aspect_ratio_detection_plan.md](visual_aspect_ratio_detection_plan.md) | [tinymediamanager_gap_analysis.md](tinymediamanager_gap_analysis.md)

---

## 1. Current Client Wiring Audit

| Client | `AspectRatioDetector` | `StillFrameGrabber` | Gap to Close |
| :--- | :--- | :--- | :--- |
| **`tfm-gui` (`apps/gui-qt` + `libs/FileManagerQt`)** | Wired for Movies (`MainWindow::detectSelectedAspect` -> `FileManagerController::detectMovieAspect`) | Not wired | Wire `grabMovieStill()` / `grabShowStill()` + `"Grab Still"` toolbar action; pass `AppConfig` tool paths (`ffmpegPath`, `gstreamerPath`) into both `detectMovieAspect()` and `grabMovieStill()`; add `detectShowAspect()`. |
| **`tfm-cli` (`apps/cli`)** | Not wired | Not wired | Add `tfm-cli aspect <video> ...` and `tfm-cli still <video> --out <path> ...` subcommands with `--backend`, `--mode`, `--count`, `--format`, `--json`. |
| **`tfm-tui` (`apps/tui`)** | Not wired | Not wired | Add `'A'` (Detect Aspect) and `'G'` (Grab Still) interactive actions on Movies/TV Shows tabs with inspector status feedback. |

---

## 2. Architecture & Data Flow

### ASCII Wiring Diagram

```text
+-------------------------------------------------------------------------------+
|               CLIENT WIRING FOR STILL GRABBER & ASPECT DETECTOR               |
|                                                                               |
|   [tfm-cli]                    [tfm-tui]                   [tfm-gui (Qt6)]    |
|   • aspect <video>             • 'A' Detect Aspect         • Detect Aspect    |
|   • still <video> --out ...    • 'G' Grab Still            • Grab Still       |
|        |                            |                            |            |
|        |                            |                            v            |
|        |                            |                  [FileManagerController]|
|        |                            |                  • detectMovieAspect()  |
|        |                            |                  • grabMovieStill()     |
|        |                            |                  • TaskScheduler +      |
|        |                            |                    TaskTracker          |
|        |                            |                            |            |
|        +----------------------------+----------------------------+            |
|                                     v                                         |
|                   [Tier 1: libs/MediaCore (Zero Qt)]                          |
|        • CompositeMediaProbe (probe duration/width/height/SAR)                |
|        • AspectRatioDetector (4 backends: Native/CLI FFmpeg & GStreamer)      |
|        • StillFrameGrabber   (4 backends: Native/CLI FFmpeg & GStreamer)      |
+-------------------------------------------------------------------------------+
```

### Mermaid Wiring Diagram

```mermaid
flowchart TD
    CLI["tfm-cli<br/>(aspect / still)"] --> CORE
    TUI["tfm-tui<br/>('A' Aspect / 'G' Grab Still)"] --> CORE
    GUI["tfm-gui MainWindow<br/>(Detect Aspect / Grab Still)"] --> CTRL["FileManagerController<br/>(TaskScheduler + TaskTracker)"]
    CTRL --> CORE

    subgraph CORE["Tier 1: libs/MediaCore (Zero Qt)"]
        PROBE["CompositeMediaProbe"]
        ASP["AspectRatioDetector<br/>(4 backends)"]
        STILL["StillFrameGrabber<br/>(4 backends)"]
    end
```

---

## 3. Detailed Client Specifications

### 3.1 `tfm-cli` (`apps/cli/CliTypes.h`, `CliParser.cpp`, `CliApp.cpp`)

1. **`tfm-cli aspect <video> [options]`**
   - Flags:
     - `--backend <auto|native-ffmpeg|native-gstreamer|ffmpeg-cli|gstreamer-cli>` (default `auto`)
     - `--mode <fast|balanced|thorough>` (default `balanced`)
     - `--luma-limit <0..255>` (default `24`)
     - `--ffmpeg <path>`, `--gst-launch <path>`
     - `--json`
   - Execution:
     1. Probe `TechInfo` via `CompositeMediaProbe` (populates `durationMs`, `width`, `height`, `aspectRatio`/SAR).
     2. Call `AspectRatioDetector::detect(fs, videoPath, tech, opts, cancel, result)`.
     3. Emit formatted table line (`aspect=2.39:1 raw=2.400 crop=1920x800+0+140 letterbox=yes pillarbox=no variable=no backend=...`) or RFC 8259 JSON.
   - Exit codes: `CliExitCode::Ok` (`0`), `CliExitCode::RuntimeError` (`1`), `CliExitCode::UsageError` (`2`).

2. **`tfm-cli still <video> --out <path-or-dir> [options]`**
   - Flags:
     - `--out <path-or-dir>` (required)
     - `--at-ms <ms>` (single-frame timestamp; default midpoint from probe if omitted)
     - `--count <1..20>` (default `1`; when `> 1`, invokes `grabBatch()` into `--out` directory)
     - `--stem <name>` (filename stem for batch mode; defaults to video filename stem)
     - `--format <jpg|png>` (default `jpg`)
     - `--max-width <px>`, `--max-height <px>` (defaults `1280`, `720`)
     - `--quality <1..100>` (default `90`)
     - `--backend <auto|native-ffmpeg|native-gstreamer|ffmpeg-cli|gstreamer-cli>` (default `auto`)
     - `--overwrite` (default `SkipExisting` unless `--overwrite` passed)
     - `--ffmpeg <path>`, `--gst-launch <path>`, `--json`
   - Execution:
     - Calls `StillFrameGrabber::grabStill()` (`count == 1`) or `StillFrameGrabber::grabBatch()` (`count > 1`) and prints saved path(s), byte sizes, and backend used (or JSON array).

### 3.2 `tfm-gui` & `FileManagerQt` (`libs/FileManagerQt/FileManagerController.{h,cpp}`, `apps/gui-qt/MainWindow.{h,cpp}`)

1. **`FileManagerController` (Tier 2):**
   - Update `detectMovieAspect()` to populate `opts.ffmpegBinary = moduleConfigs_.app.ffmpegPath` and `opts.gstLaunchBinary = moduleConfigs_.app.gstreamerPath`.
   - Add `grabMovieStill(const QList<int>& rows, std::size_t count = 1U, tfm::media::StillImageFormat format = tfm::media::StillImageFormat::Jpeg)`:
     - Runs on `scheduler_` with `TaskTracker` progress (`"Grab Still / Thumb"`).
     - Resolves each selected movie's primary video file via `sourceRegistry_` root + `mf.relativePath`.
     - Calls `StillFrameGrabber::grabBatch()` into the video's parent directory using the video stem (`<stem>-thumb.jpg` for `count == 1`, or `<stem>-fanart1..N.jpg`).
     - Attaches newly generated artwork (`ArtworkKind::Thumb` or `ArtworkKind::Fanart`) to `Movie::artwork`, persists per-source snapshots to SQLite, and emits `stillGrabCompleted(int grabbedCount)` + `statusChanged(...)`.
   - Add `stillGrabCompleted(int grabbedCount)` signal on `FileManagerController`.

2. **`MainWindow` (Tier 3):**
   - Add `"Grab Still"` toolbar action next to `"Detect Aspect"` (connected to `MainWindow::grabSelectedStill()`).
   - `MainWindow::grabSelectedStill()` collects selected rows from the Movies table proxy model and calls `controller_.grabMovieStill(rows, 1U, StillImageFormat::Jpeg)`.

### 3.3 `tfm-tui` (`apps/tui/TuiTypes.h`, `TuiState.cpp`, `TuiApp.cpp`, `TuiRenderer.cpp`)

- Add `std::string filePath{}` and `std::uint64_t durationMs{0U}` to `TuiItem`.
- Add two TUI actions on Movies/TV Shows tabs:
  - `'A'` -> triggers `AspectRatioDetector::detect()` on the selected item's `filePath`, updating `state.statusText` and appending detected aspect ratio to `item.techLines`.
  - `'G'` -> triggers `StillFrameGrabber::grabStill()` to save `<stem>-thumb.jpg` next to the selected item's `filePath`, updating `state.statusText`.
- Update the TUI footer hint bar to display `[A] Aspect  [G] Still` on Movies/TV Shows tabs.

---

## 4. Step-by-Step Implementation Plan

### Step 1: Wire `tfm-cli aspect` & `tfm-cli still` (`apps/cli`)
- Extend `CliCommandKind` and `CliRequest` in [CliTypes.h](../apps/cli/CliTypes.h).
- Parse `aspect` and `still` subcommands and all flags (with strict range/enum validation) in [CliParser.cpp](../apps/cli/CliParser.cpp) and document in `usageText()`.
- Implement `runAspect()` and `runStill()` in [CliApp.cpp](../apps/cli/CliApp.cpp).
- **Verify:** `TestCliParser` and `TestCliApp` compile and pass.

### Step 2: Wire `StillFrameGrabber` & `AppConfig` Paths in `FileManagerQt` & `MainWindow`
- Update `detectMovieAspect()` and add `grabMovieStill()` + `stillGrabCompleted` signal in [FileManagerController.h](../libs/FileManagerQt/FileManagerController.h) and [FileManagerController.cpp](../libs/FileManagerQt/FileManagerController.cpp).
- Add `"Grab Still"` toolbar action and `grabSelectedStill()` in [MainWindow.h](../apps/gui-qt/MainWindow.h) and [MainWindow.cpp](../apps/gui-qt/MainWindow.cpp).
- **Verify:** `FileManagerQt`, `GuiQtCore`, `tfm-gui`, and `TestFileManagerQt` compile cleanly (clearing AutoMOC `.dir` folders since headers change).

### Step 3: Wire `'A'` (Aspect) & `'G'` (Grab Still) in `tfm-tui` (`apps/tui`)
- Extend `TuiItem` in [TuiTypes.h](../apps/tui/TuiTypes.h), add `'A'` / `'G'` key handling in [TuiState.cpp](../apps/tui/TuiState.cpp) / [TuiApp.cpp](../apps/tui/TuiApp.cpp), and update footer hints in [TuiRenderer.cpp](../apps/tui/TuiRenderer.cpp).
- **Verify:** `TuiCore`, `tfm-tui`, and `TestTuiApp` compile and pass.

### Step 4: Edge-Case & Regression Unit Tests + Full Verification Gate
- Extend [TestCliParser.cpp](../tests/CliTuiTests/TestCliParser.cpp) & [TestCliApp.cpp](../tests/CliTuiTests/TestCliApp.cpp):
  - Parse valid `aspect` and `still` invocations with all flags; reject invalid `--backend`, `--mode`, `--format`, `--quality 0/101`, `--luma-limit 256`, missing `--out`, and path traversal `--out`.
  - Verify `runAspect()` / `runStill()` return `RuntimeError` cleanly on missing video or unavailable explicit binary (both text and `--json`).
- Extend [TestTuiApp.cpp](../tests/CliTuiTests/TestTuiApp.cpp):
  - Verify pressing `'A'` and `'G'` on Movies tab updates `statusText` cleanly without crashing when no media binary is installed or no video is selected.
- Extend [TestFileManagerQt.cpp](../tests/FileManagerQtTests/TestFileManagerQt.cpp):
  - Verify `MainWindow::grabSelectedStill()` and `FileManagerController::grabMovieStill()` execute asynchronously via `TaskScheduler` and emit `stillGrabCompleted` cleanly.
- Run full `RelWithDebInfo` build, full CTest suite (`231+` tests, 100% pass), and all 4 static compliance scripts (`verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, `verify_relative_paths.py --strict`).

---

## 5. Affected Files Summary

| File | Action | Purpose |
| :--- | :--- | :--- |
| `apps/cli/CliTypes.h` | Modify | Add `Aspect` / `Still` commands and request fields |
| `apps/cli/CliParser.cpp` | Modify | Parse & validate `aspect` and `still` subcommands |
| `apps/cli/CliApp.cpp` | Modify | Implement `runAspect()` and `runStill()` |
| `libs/FileManagerQt/FileManagerController.{h,cpp}` | Modify | Add `grabMovieStill()`, `stillGrabCompleted`, and wire `AppConfig` binary paths |
| `apps/gui-qt/MainWindow.{h,cpp}` | Modify | Add `"Grab Still"` toolbar action and `grabSelectedStill()` |
| `apps/tui/TuiTypes.h`, `TuiState.cpp`, `TuiApp.cpp`, `TuiRenderer.cpp` | Modify | Add `'A'` (Aspect) and `'G'` (Grab Still) actions and footer hints |
| `tests/CliTuiTests/TestCliParser.cpp`, `TestCliApp.cpp`, `TestTuiApp.cpp` | Modify | Parser, runtime, edge-case, and TUI keybinding tests |
| `tests/FileManagerQtTests/TestFileManagerQt.cpp` | Modify | Async `grabMovieStill()` & `grabSelectedStill()` Qt integration tests |
| `docs/media_tools_client_wiring_plan.md` | Create | Detailed implementation plan |
