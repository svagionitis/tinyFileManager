# Implementation Plan: Optional OS Keychain (`ISecretStore`) (*Core Seam Implemented*)

> Parent plan: [scraper_settings_plan.md](scraper_settings_plan.md) | Related: [scraper_interface_options_plan.md](scraper_interface_options_plan.md) | [tui_scraper_settings_plan.md](tui_scraper_settings_plan.md)

Clean-slate design and implementation plan for **Item 6 of Section 8** in [scraper_settings_plan.md](scraper_settings_plan.md): introducing an optional, zero-Qt `ISecretStore` seam so `ScraperConfigStore` can offload `apiKey` and `ScraperOptionType::Secret` values to the OS keychain instead of writing plaintext secrets to disk.

> **Security premise:** Deliberately avoids tinyMediaManager's hardcoded static AES key/salt/IV. When no OS keychain is configured or available, behavior remains unchanged (atomic JSON with POSIX `0600` permissions and strict redaction).

---

## 1. Current State & Exact Gap

- [ScraperConfigStore.h](../libs/ScraperCore/ScraperConfigStore.h) persists `apiKey` and `ScraperOptionType::Secret` options in `<dir>/<providerId>.json` via `IFileSystem::writeAtomic()`.
- [ScraperConfigStore.cpp](../libs/ScraperCore/ScraperConfigStore.cpp#L62-L108) already separates `toJson()` (raw) and `toRedactedJson()` (`<REDACTED>` / `<EMPTY>`).
- There is no `ISecretStore` interface, no sentinel reference format, and no OS credential backend (Windows Credential Manager / Linux `libsecret`).

---

## 2. Target Architecture

### ASCII Diagram: Optional Keychain Seam

```
+-------------------------------------------------------------------------------+
|  ScraperConfigStore (libs/ScraperCore/ScraperConfigStore.{h,cpp})             |
|    - Optional ISecretStore* secretStore_{nullptr}                             |
|    - Key format: "scraper.<providerId>.apiKey"                                |
|                  "scraper.<providerId>.<optionKey>"                           |
|    - JSON sentinel when stored in keychain: "__keychain__"                    |
+-------------------------------------------------------------------------------+
                                       |
               +-----------------------+-----------------------+
               v (secretStore_ == nullptr                      v (isAvailable())
                  or !isAvailable())
+-------------------------------+               +-------------------------------+
|  Fallback (current behavior)  |               |  ISecretStore Backends        |
|    Plaintext atomic JSON      |               |    - Win32 CredMan (<wincred>)|
|    POSIX 0600 + strict redact |               |    - Linux libsecret (opt-in) |
+-------------------------------+               |    - NullSecretStore          |
                                                |    - FakeSecretStore (tests)  |
                                                +-------------------------------+
```

### Mermaid Diagram: Save / Load Decision Flow

```mermaid
flowchart TD
    SAVE["ScraperConfigStore::save()"] --> CHK{"secretStore != null<br/>AND isAvailable()?"}
    CHK -->|No| PLAIN["Write value in JSON<br/>(atomic, redacted in logs)"]
    CHK -->|Yes| EMPTY{"Secret empty?"}
    EMPTY -->|Yes| ERASE["secretStore.erase(key)<br/>write empty string in JSON"]
    EMPTY -->|No| PUT["secretStore.set(key, val)"]
    PUT -->|Ok| SENT["Write '__keychain__' in JSON"]
    PUT -->|Error| FAIL["Fail closed (FileError::IoError)<br/>never downgrade to plaintext"]
```

---

## 3. Exact API & Security Design

### 3.1 `libs/ScraperCore/ISecretStore.h`

```cpp
enum class SecretError : std::uint8_t {
    Ok = 0U,
    NotFound,
    Unavailable,
    InvalidKey,
    IoError
};

class ISecretStore {
public:
    virtual ~ISecretStore() = default;

    [[nodiscard]] virtual bool isAvailable() const noexcept = 0;
    [[nodiscard]] virtual SecretError get(std::string_view key, std::string& outValue) const = 0;
    [[nodiscard]] virtual SecretError set(std::string_view key, std::string_view value) = 0;
    [[nodiscard]] virtual SecretError erase(std::string_view key) = 0;
};
```

- **Key validation (`isValidSecretKey()`):** ASCII `[a-zA-Z0-9_.-]`, length `1..128`, rejects `..`, `/`, `\`, NUL bytes (zero heap, `noexcept`).
- **Max secret size:** `4096U` bytes (`ScraperOptionDef::kMaxTextBytes`).
- **Sentinel constant:** `static constexpr std::string_view kKeychainSentinel{"__keychain__"};`

### 3.2 `ScraperConfigStore` Integration (`libs/ScraperCore/ScraperConfigStore.{h,cpp}`)

- Keep existing constructor unchanged (`secretStore_ = nullptr` by default).
- Add `void setSecretStore(ISecretStore* store) noexcept;`.
- **`save()`:**
  - If `secretStore_ != nullptr && secretStore_->isAvailable()`:
    - For `apiKey` and every `ScraperOptionType::Secret` option:
      - If value is non-empty: call `secretStore_->set(key, value)`. On failure, return `FileError::IoError` immediately (**fail closed** — do not write plaintext to disk!). Write `"__keychain__"` into JSON.
      - If value is empty: call `secretStore_->erase(key)` (ignore `NotFound`) and write `""` into JSON.
- **`load()`:**
  - Parse JSON as today.
  - Whenever `apiKey` or a `Secret` option equals `"__keychain__"`:
    - If `secretStore_ != nullptr && secretStore_->isAvailable()`, resolve via `secretStore_->get(key, resolved)`.
    - If `secretStore_` is null/unavailable or returns `NotFound`, leave value empty (do not treat sentinel literal `"__keychain__"` as a real API key!).
- **`reset()`:**
  - If `secretStore_ != nullptr && secretStore_->isAvailable()`, erase `apiKey` and every `Secret` option key before saving defaults.
- **`toRedactedJson()`:**
  - Continues masking both raw secrets and `"__keychain__"` as `<REDACTED>` (and empty as `<EMPTY>`).

### 3.3 Optional Platform Backends

- **`NullSecretStore`** (header-only in `ISecretStore.h`): `isAvailable() == false`, returns `SecretError::Unavailable`.
- **`WinSecretStore`** (`#ifdef _WIN32`, `libs/ScraperCore/WinSecretStore.{h,cpp}`): uses Win32 Credential Manager (`CredReadW` / `CredWriteW` / `CredDeleteW` from `<wincred.h>`, target `"tinyFileManager/" + key`, `CRED_TYPE_GENERIC`, `CRED_PERSIST_LOCAL_MACHINE`). Links `advapi32` (Windows system lib, zero external deps).
- **`LibSecretStore`** (`#ifdef TFM_HAS_LIBSECRET`, opt-in CMake flag `-DTFM_ENABLE_LIBSECRET=ON`): wraps `libsecret` sync API. Default `OFF` so Linux builds stay zero-extra-dep.

---

## 4. Verifiable Execution Steps (`Step -> verify`)

1. **Add `ISecretStore.h` (`NullSecretStore`, `SecretError`, `isValidSecretKey`)**
   - Pure C++17, zero Qt, `#pragma once`, `<cstdint>`, `std::`, `[[nodiscard]]`, `noexcept`.
   - *Verify:* compiles cleanly under `-Wall -Wextra -pedantic -Werror` and `/W4`.

2. **Wire optional `ISecretStore*` seam into `ScraperConfigStore.{h,cpp}`**
   - Add `setSecretStore()`, sentinel `"__keychain__"` resolution, fail-closed `save()`, and `reset()` erasure.
   - *Verify:* existing `TestScraperConfig` tests stay 100% green when `secretStore_ == nullptr`.

3. **Add `FakeSecretStore` & edge-case tests (`tests/ScraperCoreTests/TestSecretStore.cpp`)**
   - Test 1: Key validation boundaries (empty, valid, length 128/129, `..`, `/`, `\`, NUL).
   - Test 2: Save with available `FakeSecretStore` writes `"__keychain__"` on disk — raw `apiKey` and `Secret` option **never** appear in the JSON file.
   - Test 3: Load resolves `"__keychain__"` back into `ScraperConfig` cleanly.
   - Test 4: Load with null/unavailable store or `NotFound` leaves secret empty (never leaks literal `"__keychain__"` as an API key).
   - Test 5: Save **fails closed** (`FileError::IoError`) when `secretStore->set()` fails — never writes plaintext fallback to disk.
   - Test 6: Saving empty secret or calling `reset()` erases keychain entries.
   - Test 7: `toRedactedJson()` masks `"__keychain__"` as `<REDACTED>`.
   - *Verify:* `TestScraperCore` and full `ctest` pass 100%.

4. **Optional platform backend (`WinSecretStore` / `LibSecretStore`)**
   - Add behind `_WIN32` / `TFM_ENABLE_LIBSECRET` and expose factory `createOsSecretStore()` returning `std::unique_ptr<ISecretStore>`.
   - Wire into Tier 2 `FileManagerControllerScrape.cpp` (optional, non-fatal fallback to `NullSecretStore`).
   - *Verify:* full build + static compliance scripts pass.

---

## 5. Out of Scope

- Hardcoded symmetric encryption keys or custom crypto wrappers (explicitly banned).
- Modifying `ScraperConfig` JSON format for non-secret fields.
