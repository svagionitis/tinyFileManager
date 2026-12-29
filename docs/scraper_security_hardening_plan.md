# Implementation Plan: Security Hardening (*Implemented*)

> Parent roadmap: [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md) | Related: [scraper_settings_plan.md](scraper_settings_plan.md) | [secret_store_keychain_plan.md](secret_store_keychain_plan.md) | [scraper_resiliency_plan.md](scraper_resiliency_plan.md)

Focused implementation plan for **Section 2.3 ("Security Hardening")** of [scraper_enhancements_roadmap.md](scraper_enhancements_roadmap.md): scrubbing in-memory credential buffers before deallocation, blocking SSRF vectors on custom `baseUrl` overrides, and enforcing owner-only (`0600`) POSIX file permissions on plaintext fallback JSON configs.

---

## 1. Current State & Exact Gap

| Component | Current Capability | Security Gap |
| :--- | :--- | :--- |
| [ScraperValueObjects.h](../libs/ScraperCore/ScraperValueObjects.h) (`ApiKey`) | Redacts secrets to `<REDACTED>` / `<EMPTY>` in `redacted()` | `std::string secret_` is released without zeroing on destruction or reassignment (memory/core-dump residue). |
| [ScraperConfigSchema.h](../libs/ScraperCore/ScraperConfigSchema.h) (`ScraperOptionValue`) | Holds `Secret` values in `textValue` alongside `Text`/`Select` | Default destructor releases `textValue` without zeroing when `type == ScraperOptionType::Secret`. |
| [ScraperConfigStore.cpp](../libs/ScraperCore/ScraperConfigStore.cpp) | Offloads secrets to `ISecretStore` when available; fails closed on keychain write error; `fromJson()` checks only length | `load()`/`save()` do not scrub temporary `std::string` buffers; plaintext fallback writes default `0644`/`umask` permissions instead of `0600`. |
| [ScraperUtils.cpp](../libs/ScraperCore/ScraperUtils.cpp) (`fetchCachedGet`) & [ScraperTypes.h](../libs/ScraperCore/ScraperTypes.h) | Accepts arbitrary `ScraperConfig::baseUrl` overrides | No scheme/host/IP SSRF guard on custom `baseUrl` or outbound request URLs (`file://`, `127.0.0.1`, `169.254.169.254`, RFC-1918, `::1`, `::ffff:127.0.0.1`). |
| [IFileSystem.h](../libs/FileCore/IFileSystem.h) (`LocalFileSystem`) | Atomic temp-file write + replace via `writeAtomic()` | No interface method to restrict file mode to owner-only (`0600` on POSIX). |

---

## 2. Target Architecture

### ASCII Diagram: Defense-in-Depth Hardening Flow

```
+-------------------------------------------------------------------------------+
|                     SECTION 2.3 SECURITY HARDENING                            |
|                                                                               |
|  [1. Secret Zeroization (In-Memory Lifecycle)]                                |
|      secureZero(buf, len)  -> volatile byte write (anti-dead-store)           |
|      • ~ApiKey() / ApiKey::operator=                                          |
|      • ~ScraperOptionValue() / operator= (when type == Secret)                |
|      • ScraperConfigStore::{load,save} temporary std::string buffers          |
|                                                                               |
|  [2. Custom baseUrl SSRF Guard (Zero-Heap, Zero-Regex)]                       |
|      validateBaseUrl(url, allowPrivateBaseUrl)                                |
|      • Require http:// or https:// (reject file://, gopher://, ftp://, ...)   |
|      • Reject NUL, whitespace, control chars, userinfo (user:pass@)           |
|      • Reject localhost, *.localhost, loopback, link-local (169.254/16),      |
|        RFC-1918, CGNAT (100.64/10), multicast, IPv6 ::1 / fc00::/7 /          |
|        fe80::/10 / ::ffff:<private> unless allowPrivateBaseUrl == true        |
|      • Enforced in ScraperConfigStore::save()/fromJson() & fetchCachedGet()   |
|                                                                               |
|  [3. Strict POSIX 0600 File Mode (Plaintext Fallback)]                        |
|      IFileSystem::setPrivateMode(path)  (default FileError::Ok on mocks)      |
|      • POSIX LocalFileSystem: ::chmod(path, S_IRUSR | S_IWUSR)  [0600]        |
|      • Win32 LocalFileSystem: documented no-op (user profile ACL)             |
|      • Called by ScraperConfigStore::save() when plaintext secret persisted   |
+-------------------------------------------------------------------------------+
```

### Mermaid Diagram: Hardened Config & Request Pipeline

```mermaid
flowchart TD
    subgraph Save["ScraperConfigStore::save()"]
        S1["validateBaseUrl(cfg.baseUrl, cfg.allowPrivateBaseUrl)"]
        S1 -->|Rejected| ERR1["Return InvalidPath / InvalidConfig"]
        S1 -->|OK| S2{"ISecretStore available?"}
        S2 -->|Yes| S3["Offload secrets + replace with __keychain__"]
        S2 -->|No| S4["Write plaintext JSON atomically"]
        S3 --> S5["writeAtomic(path, raw)"]
        S4 --> S6["writeAtomic(path, raw) -> setPrivateMode(0600)"]
        S5 & S6 --> S7["secureZero() temporary secret buffers"]
    end

    subgraph Runtime["fetchCachedGet()"]
        R1["Check scheme/host SSRF policy on req.url"]
        R1 -->|Blocked| ERR2["Return ScraperError::InvalidConfig"]
        R1 -->|Allowed| R2["Cache -> RateLimiter -> IHttpClient::get()"]
    end
```

---

## 3. Exact Design Details

### 3.1 Secret Buffer Zeroization (`libs/ScraperCore`)

Add a small internal helper in [ScraperValueObjects.h](../libs/ScraperCore/ScraperValueObjects.h) / `ScraperValueObjects.cpp` (reused by `ScraperConfigSchema.cpp` and `ScraperConfigStore.cpp` — zero external deps, cross-platform):

```cpp
/// @brief Overwrite a byte buffer via volatile writes to prevent dead-store elimination.
/// @param[in,out] buf Mutable buffer pointer (no-op if nullptr or len == 0).
/// @param[in] len Number of bytes to scrub.
void secureZero(void* buf, std::size_t len) noexcept;

/// @brief Scrub and clear a std::string holding sensitive data.
/// @param[in,out] secret String whose active bytes are zeroized before clearing.
void secureZeroStr(std::string& secret) noexcept;
```

Implementation invariants:
- `secureZero()` writes `0U` through `volatile std::uint8_t*` (works identically on GCC, Clang, and MSVC without platform-specific intrinsics; optional `#if defined(_WIN32)` `SecureZeroMemory` is unnecessary because volatile byte stores already prevent DCE under `-O2`/`-O3`).
- `secureZeroStr()` calls `secureZero(secret.data(), secret.size())` when `!secret.empty()`, then `secret.clear()`.
- **Note on SSO & copies:** `std::string` copy-construction in callers is unavoidable while passing values; zeroizing in destructors and move/copy-assignment covers both heap-allocated and SSO buffers cleanly before reuse or release.

Apply to:
1. **`ApiKey`** ([ScraperValueObjects.h](../libs/ScraperCore/ScraperValueObjects.h), [ScraperValueObjects.cpp](../libs/ScraperCore/ScraperValueObjects.cpp)):
   - Explicit `~ApiKey() noexcept` calling `secureZeroStr(secret_)`.
   - Rule of Five: `ApiKey(const ApiKey&) = default;`, `ApiKey(ApiKey&& other) noexcept`, `ApiKey& operator=(const ApiKey& other)`, `ApiKey& operator=(ApiKey&& other) noexcept` — assignment scrubs existing `secret_` before overwriting; move scrubs moved-from `other.secret_`.
2. **`ScraperOptionValue`** ([ScraperConfigSchema.h](../libs/ScraperCore/ScraperConfigSchema.h), [ScraperConfigSchema.cpp](../libs/ScraperCore/ScraperConfigSchema.cpp)):
   - Explicit `~ScraperOptionValue() noexcept`: if `type == ScraperOptionType::Secret`, call `secureZeroStr(textValue)`.
   - Rule of Five: scrub old `textValue` before overwriting when `type == ScraperOptionType::Secret`, and scrub moved-from `other.textValue` on move.
3. **`ScraperConfigStore`** ([ScraperConfigStore.cpp](../libs/ScraperCore/ScraperConfigStore.cpp)):
   - Scrub temporary `apiVal`, `resolved`, `payload`, and `raw` buffers in `load()` / `save()` on both success and error returns (via small RAII scope guard or explicit `secureZeroStr` before returning).

### 3.2 Custom `baseUrl` SSRF Guard (`libs/ScraperCore/ScraperUtils.{h,cpp}`)

Add a **zero-heap, zero-regex, `noexcept`** validator complying with CERT `STR37-C` (ASCII-only helpers from `AsciiUtils.h`):

```cpp
/// @enum UrlGuardResult
/// @brief Validation outcome for custom scraper baseUrl / outbound HTTP targets.
enum class UrlGuardResult : std::uint8_t {
    Ok = 0U,
    Empty,
    InvalidSyntax,
    UnsupportedScheme,
    ContainsUserInfo,
    BlockedHost
};

/// @brief Validate an HTTP(S) baseUrl against SSRF vectors (zero-heap, noexcept).
/// @param[in] url Candidate base URL.
/// @param[in] allowPrivate If true, permit loopback, link-local, and private IP ranges.
/// @return UrlGuardResult::Ok if allowed; specific rejection reason otherwise.
[[nodiscard]] UrlGuardResult validateBaseUrl(std::string_view url,
                                             bool allowPrivate = false) noexcept;
```

Validation rules (checked in order):
1. Empty `url` -> `UrlGuardResult::Empty` (callers treat empty `baseUrl` as "use built-in provider default").
2. Control chars (`byte < 0x21U || byte == 0x7FU`), spaces, or embedded NUL -> `InvalidSyntax`.
3. Scheme (ASCII case-insensitive): must start with `http://` or `https://` -> else `UnsupportedScheme`.
4. Authority slice (up to first `/`, `?`, or `#`):
   - Empty host -> `InvalidSyntax`.
   - Contains `@` -> `ContainsUserInfo` (blocks `https://trusted.com@127.0.0.1` tricks).
   - Port validation if present (`:` after host or after `]` for IPv6): digits only, range `1..65535`.
5. Host blocking (when `allowPrivate == false`):
   - Strip trailing dot(s) (`localhost.` -> `localhost`).
   - Exact/suffix match (ASCII case-insensitive): `localhost`, `*.localhost`.
   - IPv4 literal (strict dotted-quad, 4 octets `0..255`, no leading zeros): block:
     - `0.0.0.0/8` (unspecified / "this network")
     - `10.0.0.0/8` (RFC-1918)
     - `100.64.0.0/10` (CGNAT RFC-6598)
     - `127.0.0.0/8` (loopback)
     - `169.254.0.0/16` (link-local & cloud metadata `169.254.169.254`)
     - `172.16.0.0/12` (RFC-1918)
     - `192.168.0.0/16` (RFC-1918)
     - `224.0.0.0/4` (multicast)
     - `240.0.0.0/4` (reserved / broadcast)
   - IPv6 literal (`[...]`):
     - `::` (unspecified), `::1` (loopback)
     - `fc00::/7` (unique local)
     - `fe80::/10` (link-local)
     - `::ffff:a.b.c.d` (IPv4-mapped): recursively apply IPv4 block rules to `a.b.c.d`.

Wiring:
- Add `bool allowPrivateBaseUrl{false};` to `ScraperConfig` ([ScraperTypes.h](../libs/ScraperCore/ScraperTypes.h)) and serialize it optionally in [ScraperConfigStore.cpp](../libs/ScraperCore/ScraperConfigStore.cpp) (defaults to `false` when omitted — safe by default).
- In `ScraperConfigStore::fromJson()` and `save()`: if `!baseUrl.empty()`, require `validateBaseUrl(baseUrl, allowPrivateBaseUrl) == UrlGuardResult::Ok` (reject with `false` / `FileError::InvalidPath`).
- In `fetchCachedGet()` ([ScraperUtils.cpp](../libs/ScraperCore/ScraperUtils.cpp)): accept an optional `bool allowPrivate = false` parameter? **No** — keep the signature minimal and check scheme/syntax + SSRF inside providers that use custom `baseUrl` via a helper or `cfg.allowPrivateBaseUrl` in `buildBaseUrl()`. Even simpler: expose `validateBaseUrl()` and enforce it in `ScraperConfigStore::fromJson()`, `ScraperConfigStore::save()`, and a `sanitizeBaseUrl(const ScraperConfig&)` helper so invalid/SSRF `baseUrl` values cannot be saved, loaded, or dispatched.
- **Note on DNS rebinding:** pure string/IP literal validation does not resolve DNS; runtime HTTP drivers are out of scope for this zero-dependency Tier 1 guard and remain noted as a future enhancement.

### 3.3 Strict POSIX `0600` File Mode (`libs/FileCore/IFileSystem.h`, `LocalFileSystem.cpp`, `ScraperConfigStore.cpp`)

Add one virtual method with a safe default to [IFileSystem.h](../libs/FileCore/IFileSystem.h):

```cpp
/// @brief Restrict file permissions to owner read/write (POSIX 0600).
/// @details On Windows, user-profile ACLs govern access and this method returns FileError::Ok.
///          Custom mock filesystems inherit a no-op returning FileError::Ok.
/// @param[in] path Existing regular file path.
/// @return FileError::Ok on success, or an error code on failure.
[[nodiscard]] virtual FileError setPrivateMode(std::string_view path) {
    static_cast<void>(path);
    return FileError::Ok;
}
```

- **`LocalFileSystem::setPrivateMode()`** ([LocalFileSystem.cpp](../libs/FileCore/LocalFileSystem.cpp)):
  - POSIX: validate non-empty path without NUL bytes, call `::chmod(cPath, S_IRUSR | S_IWUSR)`, map `errno` (`ENOENT` -> `NotFound`, `EACCES`/`EPERM` -> `PermissionDenied`, else `IoError`).
  - Win32: return `FileError::Ok` (per-user profile ACLs isolate `%LOCALAPPDATA%` / `%APPDATA%`).
- **`ScraperConfigStore::save()`** ([ScraperConfigStore.cpp](../libs/ScraperCore/ScraperConfigStore.cpp)):
  - Detect `const bool wrotePlaintextSecret` (true when `!keychainActive` and either `!config.apiKey.empty()` or any `Secret` option is non-empty).
  - After `fs.writeAtomic(path, raw)` succeeds, if `wrotePlaintextSecret`, call `fs.setPrivateMode(path)` and propagate any error (fail closed rather than silently leaving world-readable credentials).

---

## 4. Implementation Steps (`Step -> verify`)

1. **Zeroization (`ScraperValueObjects.{h,cpp}`, `ScraperConfigSchema.{h,cpp}`)**
   - Add `secureZero()` / `secureZeroStr()`.
   - Implement Rule-of-Five zeroizing destructors/assignment/move on `ApiKey` and `ScraperOptionValue`.
   - Scrub temporary secret buffers in `ScraperConfigStore::{load,save}`.
   - *Verify:* unit tests check moved-from/reassigned `ApiKey` and `ScraperOptionValue` are empty and scrubbed; compile clean under `-Wall -Wextra -pedantic -Werror`.

2. **SSRF guard (`ScraperUtils.{h,cpp}`, `ScraperTypes.h`, `ScraperConfigStore.cpp`)**
   - Add `UrlGuardResult` and zero-heap `noexcept` `validateBaseUrl(url, allowPrivate)`.
   - Add `allowPrivateBaseUrl{false}` to `ScraperConfig` and persist in `ScraperConfigStore`.
   - Enforce `validateBaseUrl()` in `ScraperConfigStore::fromJson()` and `save()`.
   - *Verify:* unit tests covering `ZeroHeapGuard`, all blocked IPv4/IPv6 ranges, userinfo tricks, trailing-dot `localhost.`, non-HTTP schemes, valid public URLs, and `allowPrivateBaseUrl == true` opt-in.

3. **POSIX `0600` mode (`IFileSystem.h`, `LocalFileSystem.cpp`, `MockFileSystem.h`, `ScraperConfigStore.cpp`)**
   - Add `IFileSystem::setPrivateMode()` and POSIX `::chmod(..., S_IRUSR | S_IWUSR)` in `LocalFileSystem`.
   - Track `setPrivateMode` calls in `MockFileSystem` (for deterministic test verification + fault injection).
   - Call `setPrivateMode()` in `ScraperConfigStore::save()` when writing plaintext secrets.
   - *Verify:* `MockFileSystem` test confirms `setPrivateMode()` is called iff plaintext secrets are written (not when `ISecretStore` offloads them, not when secrets are empty), and fault-injection test confirms error propagation; POSIX `LocalFileSystem` test checks `(st.st_mode & 0777) == 0600`.

4. **Regression, Compliance & Sanitizers**
   - Run full `ctest --test-dir build --output-on-failure`.
   - Run `verify_iwyu_cstdint.py`, `verify_type_conversions.py`, `verify_function_lengths.py`, `verify_relative_paths.py`.
   - Run Clang 14 ASan/UBSan on `TestScraperCore` and `TestFileCore`.

---

## 5. Edge-Case & MC/DC Test Matrix

| Area | Edge Cases & Independence Vectors |
| :--- | :--- |
| **`secureZero` / `ApiKey` / `ScraperOptionValue`** | `nullptr`/0-length no-op; SSO string (< 15B) and heap string (> 1 KiB); move constructor/assignment zeroes source; copy assignment zeroes prior value; `Text` option unchanged while `Secret` option is scrubbed |
| **`validateBaseUrl`** | Empty (`Empty`), `file:///etc/passwd`, `ftp://host`, `gopher://host`, `https://user:pass@example.com`, `https://example.com:0`, `https://example.com:65536`, `https://example.com:abc`, control char/space/NUL, `http://localhost`, `http://LOCALHOST.`, `http://sub.localhost`, `http://127.0.0.1`, `http://127.255.255.254`, `http://0.0.0.0`, `http://10.0.0.1`, `http://100.64.0.1`, `http://169.254.169.254`, `http://172.16.0.1`, `http://172.31.255.255` (blocked) vs `http://172.32.0.1` (allowed), `http://192.168.1.1`, `http://224.0.0.1`, `http://[::1]`, `http://[::]`, `http://[fc00::1]`, `http://[fd12::1]`, `http://[fe80::1]`, `http://[::ffff:127.0.0.1]`, `http://[::ffff:169.254.169.254]`, `http://[::ffff:8.8.8.8]` (allowed); `allowPrivate = true` allows loopback/RFC-1918 while still rejecting `file://`, userinfo, and invalid syntax; `ZeroHeapGuard` asserts `0` allocations |
| **`setPrivateMode` (`0600`)** | Plaintext `apiKey` -> calls `setPrivateMode()` and sets POSIX `0600`; plaintext `Secret` option (empty `apiKey`) -> calls `setPrivateMode()`; empty secrets -> skips `setPrivateMode()`; active `ISecretStore` -> skips `setPrivateMode()`; `setPrivateMode()` failure -> `save()` propagates error; missing/NUL path -> `NotFound`/`InvalidPath` |

---

## 6. Out of Scope / Deferred

- **DNS rebinding resolution guard:** Requires OS socket resolution hook inside the concrete HTTP transport driver (`IHttpClient` implementation), separate from zero-dependency `ScraperUtils`.
- **Win32 custom DACL tightening:** `LocalFileSystem::setPrivateMode()` relies on Windows per-user profile ACLs; explicit `SetNamedSecurityInfoW` DACL replacement can be added if multi-user shared directories are later supported.
