# Implementation Plan: Persistent HTTP Response Cache (`SqliteResponseCacheStore`) (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) (Section 2.8) | Related: [scraper_resiliency_plan.md](scraper_resiliency_plan.md) | [http_client_driver_plan.md](http_client_driver_plan.md) | [catalog_schema.md](protocols/catalog_schema.md)

Detailed plan for adding **cross-restart SQLite-backed persistence** to [ResponseCache](../libs/ScraperCore/ResponseCache.h) so repeated `tfm-cli`, `tfm-tui`, `tfm-gui`, and `tfm-scraper-gui` runs reuse cached HTTP payloads and short-TTL negative (`404`) entries without burning provider rate limits or repeating network calls.

Uses the **already-vendored `tfm_sqlite3`** target — zero new external dependencies, zero Qt, and zero breaking changes to existing `ResponseCache` callers.

---

## 1. Current State & Exact Gap

| Component | Current State | Gap |
| :--- | :--- | :--- |
| [ResponseCache.h](../libs/ScraperCore/ResponseCache.h) / `.cpp` | Thread-safe bounded LRU + TTL cache (`lookup`, `get`, `put`, `putNegative`, `clear`, `size`). | Pure in-memory; all cached payloads and negative `404` hits vanish on process exit. |
| **Clock source** | Defaults to `std::chrono::steady_clock`. | Monotonic clocks reset across reboots/processes and cannot be compared to persisted `expires_at_ms`. |
| [ScraperUtils.cpp](../libs/ScraperCore/ScraperUtils.cpp) (`fetchCachedGet`) | Calls `cache->lookup()`, `cache->put()`, and `cache->putNegative()`. | Works unchanged once `ResponseCache` delegates misses/writes to an optional backing store. |
| [libs/ScraperCore/CMakeLists.txt](../libs/ScraperCore/CMakeLists.txt) | Links `MediaCore`, `FileCore`, `Threads::Threads`. | Does not yet link `PRIVATE tfm_sqlite3` directly. |

---

## 2. Target Architecture

### ASCII Diagram: Two-Tier Cache (L1 Memory + L2 SQLite)

```
+-------------------------------------------------------------------------------+
|               fetchCachedGet()  (unchanged call sites)                        |
+-------------------------------------------------------------------------------+
                                       │
                                       ▼
+-------------------------------------------------------------------------------+
|                 ResponseCache (L1 In-Memory LRU + Mutex)                      |
|  • lookup(key) hit & not expired -> return Hit / NegativeHit immediately      |
|  • miss in L1 & store_ != nullptr -> query L2 store_->load(key, nowWallMs)    |
|      • L2 hit  -> promote into L1 LRU & return Hit / NegativeHit              |
|      • L2 miss -> return Miss (caller performs HTTP request)                  |
|  • put() / putNegative() -> update L1 LRU + write-through store_->save(...)   |
|  • clear() -> clear L1 LRU + store_->clear()                                  |
+-------------------------------------------------------------------------------+
                                       │
                                       ▼
+-------------------------------------------------------------------------------+
|              IResponseCacheStore (abstract seam, zero Qt)                     |
|  • load(key, nowMs, outEntry) -> bool                                         |
|  • save(key, body, expiresAtMs, negative, nowMs) -> bool                      |
|  • remove(key) -> void                                                        |
|  • clear() -> void                                                            |
|  • pruneExpired(nowMs) -> std::size_t                                         |
+-------------------------------------------------------------------------------+
                                       │
                                       ▼
+-------------------------------------------------------------------------------+
|     SqliteResponseCacheStore (<dataDir>/http_cache.sqlite, WAL mode)          |
|  • Dedicated DB file (keeps catalog.sqlite schema/backups clean & small)      |
|  • Schema v1: http_cache(cache_key PK, body BLOB, expires_at_ms, negative,    |
|                          last_access_ms, byte_size)                           |
|  • Bounds: maxEntries (default 4096), maxEntryBytes (2 MiB),                  |
|            maxTotalBytes (64 MiB), LRU eviction + expired pruning             |
|  • Strict path-traversal guard + POSIX 0600 file permissions                  |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Lookup, Write-Through & Eviction Flow

```mermaid
flowchart TD
    CALL["fetchCachedGet(cacheKey)"] --> L1{"L1 Memory LRU<br/>Valid Hit?"}
    L1 -->|Yes| RET["Return Hit / NegativeHit"]
    L1 -->|No| HAS_L2{"L2 Store<br/>Attached?"}
    HAS_L2 -->|No| MISS["Return Miss -> HTTP GET"]
    HAS_L2 -->|Yes| L2{"store_->load(key, nowWallMs)"}
    L2 -->|Hit &amp; Unexpired| PROM["Promote into L1 LRU<br/>Update last_access_ms"]
    PROM --> RET
    L2 -->|Miss / Expired| MISS
    MISS -->|200 OK| PUT["put(key, body) -> L1 + L2 save()"]
    MISS -->|404 NotFound| PNEG["putNegative(key, negTtlMs) -> L1 + L2 save()"]
    PUT & PNEG --> EVICT{"Over maxEntries or<br/>maxTotalBytes?"}
    EVICT -->|Yes| PRUNE["Prune expired first,<br/>then oldest last_access_ms"]
    EVICT -->|No| DONE["Done"]
    PRUNE --> DONE
```

---

## 3. SQLite Schema (`<dataDir>/http_cache.sqlite`)

Store the HTTP cache in its **own** SQLite database file (`<dataDir>/http_cache.sqlite`) rather than inside `catalog.sqlite` so:
- Users can delete or nuke the cache anytime without risking catalog data.
- `catalog.sqlite` backups remain small and fast.
- No schema bump is required in [catalog_schema.md](protocols/catalog_schema.md).

```sql
PRAGMA journal_mode = WAL;
PRAGMA synchronous = NORMAL;   -- Rebuildable cache: faster writes, safe WAL consistency
PRAGMA busy_timeout = 3000;    -- Tolerate concurrent CLI + GUI access

CREATE TABLE IF NOT EXISTS http_cache_meta (
    key   TEXT PRIMARY KEY,
    value TEXT NOT NULL
);
-- Seed: ('schema_version', '1')

CREATE TABLE IF NOT EXISTS http_cache (
    cache_key      TEXT PRIMARY KEY NOT NULL,
    body           BLOB NOT NULL,
    expires_at_ms  INTEGER NOT NULL,
    negative       INTEGER NOT NULL CHECK (negative IN (0, 1)),
    last_access_ms INTEGER NOT NULL,
    byte_size      INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_http_cache_expires
    ON http_cache (expires_at_ms);

CREATE INDEX IF NOT EXISTS idx_http_cache_lru
    ON http_cache (last_access_ms);
```

---

## 4. API & File Layout (`libs/ScraperCore/`)

Keep [ResponseCache.h](../libs/ScraperCore/ResponseCache.h) source-compatible for all existing callers (default `store_ = nullptr` preserves pure in-memory behavior and `steady_clock`).

```
libs/ScraperCore/
├── IResponseCacheStore.h          # Pure virtual persistence seam + CacheRecord struct
├── SqliteResponseCacheStore.h/.cpp # RAII sqlite3 store (WAL, bounds, LRU/TTL pruning)
├── ResponseCache.h/.cpp           # Additive attachStore() + wall-clock support when persistent
└── CMakeLists.txt                 # Add sources + link PRIVATE tfm_sqlite3
```

### `IResponseCacheStore` Seam

```cpp
struct CacheRecord final {
    std::string body{};
    std::int64_t expiresAtMs{0};
    bool negative{false};
};

class IResponseCacheStore {
public:
    virtual ~IResponseCacheStore() = default;

    [[nodiscard]] virtual bool load(std::string_view key,
                                    std::int64_t nowMs,
                                    CacheRecord& out) = 0;

    [[nodiscard]] virtual bool save(std::string_view key,
                                    std::string_view body,
                                    std::int64_t expiresAtMs,
                                    bool negative,
                                    std::int64_t nowMs) = 0;

    virtual void remove(std::string_view key) = 0;
    virtual void clear() = 0;
    virtual std::size_t pruneExpired(std::int64_t nowMs) = 0;
};
```

### `SqliteResponseCacheStore::Config`

```cpp
struct Config final {
    std::string dbPath{};                       ///< Rejects empty, NUL, or ".." traversal.
    std::size_t maxEntries{4096U};              ///< Row count cap (>= 1).
    std::size_t maxEntryBytes{2U * 1024U * 1024U};   ///< Per-entry body cap (2 MiB).
    std::size_t maxTotalBytes{64U * 1024U * 1024U};  ///< Aggregate body cap (64 MiB).
    bool enforcePrivateMode{true};              ///< Apply POSIX 0600 on DB file.
};
```

### `ResponseCache` Additive Changes

- Keep existing constructor signature intact (`maxEntries`, `ttlMs`, `clockFn`).
- Add `void attachStore(std::shared_ptr<IResponseCacheStore> store);`
  - When `store != nullptr` and no custom `clockFn` was supplied, switch default clock to `std::chrono::system_clock` (UTC epoch ms) so TTLs survive process restarts.
- On `lookup()` L1 miss: call `store_->load(key, now, rec)`. If valid, insert into L1 LRU and return `Hit` or `NegativeHit`.
- On `put()` / `putNegative()`: update L1 LRU and call `store_->save(...)` (errors fail soft — cache never breaks scraping).
- On `clear()`: clear L1 LRU and call `store_->clear()`.
- On `size()`: keep returning L1 count (add `storeSize()` or expose on `SqliteResponseCacheStore::entryCount()`).

---

## 5. Safety, Concurrency & Operational Invariants

1. **Zero secrets in cache keys or values:** Callers must continue passing sanitized cache keys (existing `ResponseCache` contract). Add a defensive guard in `SqliteResponseCacheStore::save()` rejecting empty keys, keys `> 1024` bytes, or keys containing NUL bytes.
2. **Path-traversal & permission safety:** Reject empty paths, NUL bytes, and `..` segments before calling `sqlite3_open_v2()`. Set POSIX `0600` mode on `<dataDir>/http_cache.sqlite` via `LocalFileSystem::setPrivateMode()`.
3. **Parameterized SQL only:** Every query uses `sqlite3_prepare_v2()` + `sqlite3_bind_text()` / `sqlite3_bind_blob64()` / `sqlite3_bind_int64()`. Zero string interpolation.
4. **RAII handles:** Wrap `sqlite3*` and `sqlite3_stmt*` with `std::unique_ptr` custom deleters (no raw `new`/`delete`).
5. **Graceful degradation on corruption:** If opening fails or `schema_version` mismatches, log a redacted warning, treat L2 as disabled (or recreate a fresh cache DB cleanly), and keep scraping operational in L1 memory.
6. **Bounded disk footprint:**
   - Reject single entries `> maxEntryBytes` (still cached in L1 if within memory limits, skipped for L2).
   - After inserts when `entryCount > maxEntries` or `totalBytes > maxTotalBytes`, prune expired rows first, then evict oldest `last_access_ms` rows inside a single transaction.
7. **Concurrent process access:** WAL mode + `busy_timeout = 3000` allows `tfm-cli` and `tfm-gui` to share `<dataDir>/http_cache.sqlite` safely without crashing on transient locks.
8. **Lock ordering:** Never hold `ResponseCache::mutex_` while performing SQLite I/O if avoidable, or keep a single dedicated mutex inside `SqliteResponseCacheStore` with strict ordering (`ResponseCache::mutex_` -> `store_->mutex_`, never reverse).
9. **No exceptions:** All operations return `bool` / `std::size_t` and never throw.
10. **Negative cache TTL cap:** Persisted negative entries keep short TTLs (default 60 s) so upstream additions appear quickly without prolonged stale `404`s.

---

## 6. Tier 3 Wiring & Maintenance

| Client / Command | Integration |
| :--- | :--- |
| **`apps/cli` (`tfm-cli`)** | *Implemented:* `tfm-cli scraper cache status|prune|clear [--data-dir <dir>] [--json]` against `<dataDir>/http_cache.sqlite`. |
| **`apps/tui` (`tfm-tui`)** | Attach `<dataDir>/http_cache.sqlite` to the shared `ResponseCache` when live caching is enabled. |
| **`apps/gui-qt` (`tfm-gui`)** | *Implemented (controller):* `attachHttpCache()`, `pruneHttpCache()`, `clearHttpCache()`, `httpCacheEntryCount()`, `httpCacheTotalBytes()`, and `responseCache()` on `FileManagerController`. |
| **`apps/scraper-imgui`** | Attach the same `<dataDir>/http_cache.sqlite` in `ScraperUiWorker`. |

---

## 7. Verifiable Implementation Steps

Each step follows `Step -> verify: [check]`:

1. **`IResponseCacheStore.h` + `ResponseCache.{h,cpp}` additive `attachStore()`:**
   - Implement L1->L2 read-through, write-through, `clear()`, and wall-clock switch when `store != nullptr` and no custom `clockFn`.
   - Verify: all existing `TestRateLimiterAndCache` tests pass unchanged; new tests with a fake `IResponseCacheStore` verify L2 promotion, write-through, and fail-soft on store errors.
2. **`SqliteResponseCacheStore.{h,cpp}` + `libs/ScraperCore/CMakeLists.txt`:**
   - Link `PRIVATE tfm_sqlite3` into `ScraperCore`.
   - Implement RAII SQLite WAL store, parameterized queries, bounds enforcement (`maxEntries`, `maxEntryBytes`, `maxTotalBytes`), expired pruning, LRU eviction, path-traversal guard, and POSIX `0600`.
   - Verify: unit tests in `tests/ScraperCoreTests/TestPersistentResponseCache.cpp` cover round-trip across reopen, negative hit persistence, TTL expiry with injectable clock, overshoot eviction, oversized entry rejection, corrupt DB recovery, path traversal rejection, SQL injection strings in keys/bodies, and concurrent 8-thread access under TSan.
3. **Wire into Tier 3 apps (`apps/cli`, `apps/tui`, `apps/gui-qt`):**
   - Attach `<dataDir>/http_cache.sqlite` and add `tfm-cli scraper cache status|prune|clear`.
   - Verify: `TestCliApp` covers `cache status|prune|clear --json` and offline behavior.
4. **Full compliance & regression gate:**
   - Verify: full `ctest --test-dir build --output-on-failure`, `./scripts/ci_sanitize_runner.sh asan ubsan tsan`, `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.

---

## 8. Edge-Case & Regression Test Matrix

| Area | Case | Expected Result |
| :--- | :--- | :--- |
| **Persistence** | `put("k", "body")` -> close -> reopen -> `lookup("k")` | Returns `CacheLookup::Hit` with `"body"` |
| **Negative cache** | `putNegative("missing", 60000)` -> reopen -> `lookup` before/after TTL | `NegativeHit` before expiry, `Miss` at/after expiry |
| **Wall clock** | Default clock with attached store | Uses `system_clock` epoch ms (not `steady_clock`) |
| **Entry cap** | Save body `> maxEntryBytes` | Rejected from L2 (L1 unaffected) |
| **LRU eviction** | Insert `maxEntries + 2` entries; access oldest | Least-recently-accessed entries evicted |
| **Byte cap** | Insert entries exceeding `maxTotalBytes` | Expired pruned first, then LRU until under cap |
| **SQL injection** | Key `'; DROP TABLE http_cache; --` | Stored/retrieved literally via bound parameters |
| **Binary payload** | Body containing embedded `\0` bytes | Exact byte-for-byte BLOB round-trip |
| **Path traversal** | `dbPath = "../evil.sqlite"` or NUL byte | Fails open cleanly, returns `false` |
| **Corrupt DB** | Garbage bytes in `http_cache.sqlite` | Fails soft without crash or exception |
| **Store error** | Fake store returns `false` on `save()` | L1 cache still returns `Hit`; scraper unaffected |
| **Concurrency** | 8 threads calling `lookup`/`put`/`pruneExpired` | Zero races under TSan |

---

## 9. Out of Scope / Deferred

- **HTTP `Cache-Control` / `ETag` / `If-None-Match` revalidation:** Uses explicit TTL configured on `ResponseCache` (keeps `IHttpClient` header contract minimal).
- **Transparent compression (zstd/gzip) of cached bodies:** Defer until disk usage warrants it; current `maxTotalBytes = 64 MiB` bounds footprint simply.
- **Sharing `http_cache.sqlite` inside `catalog.sqlite`:** Intentionally separate so cache clearing never touches user metadata.
