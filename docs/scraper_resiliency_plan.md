# Implementation Plan: Resiliency & Quota Efficiency (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) | Related: [scraper_wire_foundations_plan.md](scraper_wire_foundations_plan.md) | [per_field_provider_routing_plan.md](per_field_provider_routing_plan.md)

Focused, minimal plan for **Section 2.2 ("Resiliency & Quota Efficiency")** of [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md): extending the existing `RateLimiter`, `ResponseCache`, `fetchCachedGet()`, and `MetaScraper` primitives with circuit-breaker cooldowns, `Retry-After` parsing, negative (`404`) caching, and bounded parallel fan-out.

---

## 1. Current State & Exact Gap

| Component | Current Capability | Gap |
| :--- | :--- | :--- |
| [RateLimiter.h](../libs/ScraperCore/RateLimiter.h) | Per-provider token bucket + `notifyRateLimited(id, retryAfterMs)` + injectable clock | No consecutive-failure circuit breaker (`5xx`/transport errors never trip cooldown). |
| [ScraperUtils.cpp](../libs/ScraperCore/ScraperUtils.cpp) | `fetchCachedGet()` checks `limiter->tryAcquire()` and `cache->get()` | Does not parse HTTP `Retry-After` headers, does not notify `RateLimiter` on `5xx`/success, and does not cache `404` misses. |
| [ResponseCache.h](../libs/ScraperCore/ResponseCache.h) | Thread-safe bounded LRU cache with positive TTL + injectable clock | No negative-entry support (`404` misses are re-fetched on every run). |
| [MetaScraper.cpp](../libs/ScraperCore/MetaScraper.cpp) | Sequential `fetchedCache` / `failedCache` across unique providers | Queries independent providers one-by-one even when multiple IDs are present. |

---

## 2. Target Architecture

### ASCII Diagram: Hardened `fetchCachedGet()` Pipeline

```
+-------------------------------------------------------------------------------+
|  fetchCachedGet(http, providerId, req, cacheKey, limiter, cache, outBody)     |
|                                                                               |
|  1. Cache lookup:                                                             |
|       Hit         -> return ScraperError::Ok (zero HTTP, zero quota)          |
|       NegativeHit -> return ScraperError::NotFound (short TTL, zero HTTP)     |
|  2. RateLimiter / Circuit Breaker:                                            |
|       !tryAcquire(providerId) -> return ScraperError::RateLimited             |
|  3. HTTP GET:                                                                 |
|       2xx         -> cache.put(key, body) + limiter.notifySuccess(id)         |
|       404         -> cache.putNegative(key, negTtlMs) + limiter.notifySuccess |
|       429         -> ms = parseRetryAfterMs(hdr) -> notifyRateLimited(id, ms) |
|       5xx / net   -> limiter.notifyFailure(id, threshold, cooldownMs)         |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Circuit Breaker & Negative Cache Flow

```mermaid
flowchart TD
    REQ["fetchCachedGet()"] --> CL{"ResponseCache::lookup()"}
    CL -->|Hit| OK["Return Ok (cached body)"]
    CL -->|NegativeHit| NF["Return NotFound (cached 404)"]
    CL -->|Miss| RL{"RateLimiter::tryAcquire()"}
    RL -->|Blocked / Open| LIM["Return RateLimited"]
    RL -->|Allowed| HTTP["IHttpClient::get()"]
    HTTP -->|2xx| S1["cache.put() + notifySuccess()"]
    HTTP -->|404| S2["cache.putNegative() + notifySuccess()"]
    HTTP -->|429| S3["parseRetryAfterMs() -> notifyRateLimited()"]
    HTTP -->|5xx / fail| S4["notifyFailure() (trip at threshold)"]
```

---

## 3. Exact Design Details

### 3.1 `RateLimiter` Circuit Breaker (`libs/ScraperCore/RateLimiter.{h,cpp}`)

- Extend `Bucket` with `std::uint32_t consecutiveFailures{0U};` (zero extra locks or maps).
- Add two small methods:
  ```cpp
  void notifySuccess(std::string_view providerId);
  void notifyFailure(std::string_view providerId,
                     std::uint32_t failureThreshold = 5U,
                     std::uint32_t cooldownMs = 30000U);
  ```
- Behavior:
  - `notifySuccess()`: resets `consecutiveFailures = 0U` (does not clear an explicit `429` cooldown unless already expired).
  - `notifyFailure()`: increments `consecutiveFailures`; when `>= failureThreshold` (clamped `>= 1U`), sets `blockedUntilMs = max(blockedUntilMs, now + cooldownMs)` and resets `consecutiveFailures = 0U` (half-open retry after cooldown expires).

### 3.2 `Retry-After` Parser (`libs/ScraperCore/ScraperUtils.{h,cpp}`)

```cpp
[[nodiscard]] std::uint32_t parseRetryAfterMs(std::string_view headerVal,
                                              std::uint32_t fallbackMs = 10000U) noexcept;
```

- Parses integer delta-seconds (trimmed ASCII digits only; zero heap, `noexcept`, CERT `STR37-C`).
- Clamps valid values into `[1000U, 300000U]` ms (`1s..5min`).
- Rejects negative numbers, empty strings, HTTP-dates, trailing garbage, and integer overflow -> returns `fallbackMs`.

### 3.3 `ResponseCache` Negative Entries (`libs/ScraperCore/ResponseCache.{h,cpp}`)

- Add `enum class CacheLookup : std::uint8_t { Miss = 0U, Hit, NegativeHit };`.
- Add `bool negative{false};` to `ResponseCache::Entry`.
- Add:
  ```cpp
  [[nodiscard]] CacheLookup lookup(std::string_view key, std::string& outBody);
  void putNegative(std::string key, std::int64_t negTtlMs = 60000);
  ```
- Existing `get()` remains 100% compatible (returns `true` only on positive `Hit`).
- Negative entries share the same bounded LRU capacity (`maxEntries_`) and TTL eviction so memory stays strictly bounded.

### 3.4 `fetchCachedGet()` Integration (`libs/ScraperCore/ScraperUtils.cpp`)

- Replace `cache->get()` with `cache->lookup()`:
  - `Hit` -> return `Ok`.
  - `NegativeHit` -> return `NotFound`.
- On HTTP response:
  - `2xx`: `cache->put()`, `limiter->notifySuccess()`.
  - `404`: `cache->putNegative(key, 60000)`, `limiter->notifySuccess()`.
  - `429`: find `Retry-After` header case-insensitively (`equalsIgnoreCase`), call `limiter->notifyRateLimited(id, parseRetryAfterMs(val))`.
  - `5xx` or transport failure: `limiter->notifyFailure(id)`.

### 3.5 Bounded Parallel Pre-Fetch in `MetaScraper` (Optional Phase 2)

- Before applying `fieldOrder` / `coreOrder`, collect the deduplicated list of provider IDs present in `idsByProvider`.
- When `uniqueIds.size() >= 2U`, launch bounded `std::async(std::launch::async, ...)` fetches capped at `kMaxParallelFetches{4U}` and store results in `fetchedCache` / `failedCache` before the deterministic single-threaded merge pass.
- Cooperative cancellation: check optional `CancelToken` before dispatching each batch.

---

## 4. Verifiable Execution Steps (`Step -> verify`)

1. **Circuit breaker in `RateLimiter.{h,cpp}`**
   - Add `consecutiveFailures`, `notifySuccess()`, `notifyFailure()`.
   - *Verify:* deterministic clock tests verify trip at threshold, block during cooldown, half-open recovery after cooldown, and reset on success.

2. **`parseRetryAfterMs()` & `ResponseCache` negative entries**
   - Add `CacheLookup`, `lookup()`, `putNegative()` in `ResponseCache.{h,cpp}`.
   - Add `parseRetryAfterMs()` and wire into `fetchCachedGet()` in `ScraperUtils.{h,cpp}`.
   - *Verify:* edge-case tests cover delta-seconds bounds, overflow/garbage rejection, `404` negative cache hit + TTL expiry, `429` `Retry-After` cooldown, and `5xx` circuit-breaker trip.

3. **Full regression & static compliance**
   - Run `TestRateLimiterAndCache`, `TestScraperCore`, `verify_iwyu_cstdint.py --strict`, `verify_function_lengths.py`, `verify_type_conversions.py`, and `verify_relative_paths.py --strict`.
   - *Verify:* zero warnings, zero errors, 100% pass.

4. **Doc sync**
   - Mark Section 2.2 items complete in [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md).

---

## 5. Out of Scope

- Disk/SQLite persistent HTTP response cache — tracked in [persistent_response_cache_plan.md](persistent_response_cache_plan.md).
- Security hardening (`baseUrl` SSRF guard, secret zeroize, POSIX `0600` — Section 2.3).
