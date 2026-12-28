# Qt Bounded `ArtworkCache` & Off-Thread Decoding Plan

Plan to extend [ArtworkCache.h](../libs/FileManagerQt/ArtworkCache.h) / [ArtworkCache.cpp](../libs/FileManagerQt/ArtworkCache.cpp) with bounded off-thread image decoding via `QImageReader::setScaledSize()` while keeping all `QPixmap` conversions and LRU mutations strictly on the GUI thread.

---

## 1. Current Baseline & Gaps

- **Already bounded LRU:** `ArtworkCache` enforces `maxEntries` (default `128U`, minimum `1U`) via `std::list` + `std::unordered_map`.
- **No off-thread decoding:** zero `QImageReader::setScaledSize()` usage exists in `libs/FileManagerQt/` or `apps/gui-qt/`.
- **No in-flight deduplication:** concurrent callers requesting the same uncached artwork key have no guard against duplicate disk decodes.

---

## 2. Architecture & Design

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|              BOUNDED ARTWORK CACHE & OFF-THREAD DECODE                |
|                                                                       |
|  GUI Thread (QObject / Views / Models)                                |
|    1. cache.get(key, pm)  --[hit]--> return immediately               |
|    2. cache.requestFile(key, path, targetSize, onReady)               |
|         • Deduplicate via inFlight_ (GUI-thread set)                  |
|         • Dispatch QThreadPool task (decodeScaledImage)               |
|                                    │                                  |
|                                    ▼  (Worker Thread — NO QPixmap!)   |
|                            [decodeScaledImage(path, targetSize)]      |
|                              • QImageReader(path)                     |
|                              • setAutoTransform(true)                 |
|                              • setScaledSize(fitKeepAspect)           |
|                              • reader.read() -> QImage                |
|                                    │                                  |
|                                    ▼  (Qt::QueuedConnection to GUI)   |
|  GUI Thread                                                           |
|    3. Remove key from inFlight_                                       |
|    4. If !img.isNull(): put(key, QPixmap::fromImage(img))             |
|    5. Invoke onReady(key, pixmap)                                     |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart LR
    CALL["GUI Caller: requestFile(key, path, targetSize, onReady)"] --> HIT{"LRU Hit?"}
    HIT -->|Yes| CB1["Invoke onReady(key, cachedPixmap)"]
    HIT -->|No| INF{"In-Flight?"}
    INF -->|Yes| SKIP["Deduplicate (wait for existing decode)"]
    INF -->|No| POOL["QThreadPool: decodeScaledImage (QImageReader::setScaledSize)"]
    POOL --> POST["Queued invoke on GUI thread: QPixmap::fromImage + put()"]
    POST --> CB2["Invoke onReady(key, pixmap)"]
```

---

## 3. Design Decisions & Safety Invariants

1. **`QPixmap` strictly on GUI thread:** worker threads only run `decodeScaledImage()` returning `QImage`. Conversion via `QPixmap::fromImage()` and LRU `put()`/`get()` run exclusively on the GUI thread via `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`.
2. **Preserve existing API:** keep `ArtworkCache(std::size_t maxEntries = 128U)`, `put()`, `get()`, `size()`, and `clear()` 100% unchanged.
3. **Pure testable decode function:** expose `[[nodiscard]] QImage decodeScaledImage(const QString& filePath, QSize targetSize);` so tests can verify scaling, EXIF auto-transform, missing/corrupt files, and invalid `targetSize` directly without threads.
4. **In-flight deduplication:** track `std::unordered_set<std::string> inFlight_` on the GUI thread. If a key is already decoding, ignore duplicate requests instead of saturating the thread pool.
5. **Cancellation safety on destruction:** inherit `QObject`? Better: hold a `std::shared_ptr<std::atomic<bool>> alive_{std::make_shared<std::atomic<bool>>(true)};` set to `false` in `~ArtworkCache()` so queued callbacks safely bail out if `ArtworkCache` is destroyed before a worker finishes.
6. **Zero raw `new`/`delete`, strict IWYU, bounded sizes:** clamp `targetSize` to `[1, 4096]` when positive; if `!targetSize.isValid() || targetSize.isEmpty()`, decode unscaled (or clamp to a safe default cap so huge malformed headers cannot OOM). Reject empty paths cleanly.

---

## 4. Planned File Changes

1. **`libs/FileManagerQt/ArtworkCache.h` & `libs/FileManagerQt/ArtworkCache.cpp`**
   - Add `using ArtworkReadyCallback = std::function<void(const std::string&, const QPixmap&)>;`.
   - Add `[[nodiscard]] QImage decodeScaledImage(const QString& filePath, QSize targetSize);`.
   - Add `[[nodiscard]] bool requestFile(const std::string& key, const QString& filePath, QSize targetSize, ArtworkReadyCallback onReady);` returning `true` if dispatched (or satisfied from cache) and `false` if deduplicated or empty path.
   - Add `[[nodiscard]] std::size_t inFlightCount() const noexcept;`.
   - Add `~ArtworkCache()` setting `*alive_ = false;` (with non-copyable/default-safe semantics).
2. **`tests/FileManagerQtTests/TestMainWindow.cpp`** (or `TestModels.cpp`)
   - Add `ArtworkCacheDecodesScaledOffThreadAndDeduplicates`:
     - Tests `decodeScaledImage()` on a temporary PNG (`400x200` scaled to `100x100` preserves aspect ratio -> `100x50`).
     - Tests `decodeScaledImage()` on empty path, missing file, and corrupt bytes (returns null `QImage` without throwing).
     - Tests `requestFile()` cache hit (invokes callback synchronously without increasing `inFlightCount()`).
     - Tests `requestFile()` duplicate key deduplication (second call returns `false` while first is pending).
     - Tests async completion populates `ArtworkCache` and invokes callback with valid `QPixmap`.
     - Tests destruction safety (destroying `ArtworkCache` with an in-flight request does not crash when event loop processes).

---

## 5. Rollout Phases (Verifiable Steps)

1. **Step 1 — Add `decodeScaledImage()` and `requestFile()`** in [ArtworkCache.h](../libs/FileManagerQt/ArtworkCache.h) and [ArtworkCache.cpp](../libs/FileManagerQt/ArtworkCache.cpp).
   - *verify:* `FileManagerQt` builds cleanly with 0 warnings.
2. **Step 2 — Add edge-case unit tests** in [TestMainWindow.cpp](../tests/FileManagerQtTests/TestMainWindow.cpp).
   - *verify:* static checks and `TestFileManagerQt` pass with zero regressions.

---

## 6. Verification Commands

```bash
# Static compliance checks
python3 .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py \
  --files libs/FileManagerQt/ArtworkCache.h libs/FileManagerQt/ArtworkCache.cpp tests/FileManagerQtTests/TestMainWindow.cpp \
  --strict
python3 scripts/verify_function_lengths.py libs/FileManagerQt tests/FileManagerQtTests
python3 scripts/verify_type_conversions.py libs/FileManagerQt tests/FileManagerQtTests
python3 .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict

# Build & targeted Qt tests
cmake --build build --target TestFileManagerQt -j 4
env LD_LIBRARY_PATH=/home/theon/Qt/6.4.2/gcc_64/lib QT_QPA_PLATFORM=offscreen \
  ./build/tests/FileManagerQtTests/TestFileManagerQt \
  --gtest_filter="*ArtworkCache*" --gtest_brief=1
```
