# tinyFileManager — Security Hardening Audit

> Parent roadmap: [implementation_plan.md](implementation_plan.md) | Phase 7 plan: [phase7_implementation_plan.md](phase7_implementation_plan.md)

## 1. Audit Scope

Covers all 146 production `.h`/`.cpp` translation units across Tier 1 (`libs/FileCore`, `libs/MediaCore`, `libs/ScraperCore`, `libs/SyncCore`), Tier 2 (`libs/FileManagerQt`), and Tier 3 (`apps/cli`, `apps/tui`, `apps/gui-qt`), plus wire/schema specs under `docs/protocols/`.

## 2. Verified Security Controls

| Control Area | Enforcement Mechanism | Verified Evidence | Status |
| :--- | :--- | :--- | :---: |
| **Zero `std::regex` on Untrusted Input** | Hand-written state machines (`FileScanner::matchesGlob`, `RenamerEngine`, `XmlLite`, `JsonLite`, `CliParser`) | Static scan across `libs/` and `apps/`: `0` occurrences in executable code | **PASS** |
| **Bounded Recursion & Payload Caps** | `XmlLite` (depth `<= 32`, `<= 4 MiB`), `JsonLite` (depth `<= 64`, `<= 16 MiB`), `BuiltinMediaProbe` (box depth `<= 16`, `<= 256 KiB`), `FileScanner` (depth `<= 32`), `MqttClient` (`<= 4 MiB`), `PeerFrameCodec` (`<= 4 MiB`), `HttpSyncChannel` (headers `<= 16 KiB`) | Exercised by `TestFuzzRegression`, `TestMediaCore`, `TestScraperCore`, `TestSyncCore` | **PASS** |
| **Path Traversal Defense** | `FileCore::RelativePath::create()` rejects `..`, NUL bytes, leading `/` or `\`, and Windows drive prefixes (`C:`) on all sync manifests and rename targets | Verified in `TestFileCore`, `TestSyncValueObjects`, `TestFuzzRegression` | **PASS** |
| **Zero-Heap `noexcept` Fast Paths (CERT ERR55-CPP)** | `FileClassifier`, `ContentHasher::update`/`finalize`, `MqttCodec::decodeHeader`, `PeerFrameCodec::decodeHeader` + `computeCrc32` | Verified with `ZeroHeapGuard` (`allocCount() == 0U`) | **PASS** |
| **Signed/Unsigned & Char Safety (MISRA 7.0.6 / INT31-C / STR37-C)** | Explicit `static_cast`, `<cstdint>` + `std::` qualification, `AsciiUtils` (zero `<cctype>` on signed `char`) | MSVC `/W4 /WX /we4365`, `verify_iwyu_cstdint.py --strict`, `verify_type_conversions.py` | **PASS** |
| **Zero Raw `new`/`delete` (RAII)** | Smart pointers (`std::unique_ptr`), STL value containers, RAII socket/terminal guards (`TcpTransport`, `NativeTerminal`) | Static scan across `libs/` and `apps/`: `0` raw `new` in executable code | **PASS** |
| **Tier 1 / CLI / TUI Zero-Qt Isolation** | `enforce_zero_qt()` in CMake + static `#include <Q` scan | `0` Qt headers in Tier 1 Core, `apps/cli`, `apps/tui` | **PASS** |
| **Credential Redaction** | `ApiKey` never prints raw secrets; `HttpSyncChannel::authHeader` and `MqttConnectOpts::password` are excluded from logs and CLI output | Verified in `ScraperValueObjects` and `TestPeerAndHttpChannels` | **PASS** |
| **Compiler Hardening** | MSVC `/guard:cf /GS /DYNAMICBASE /NXCOMPAT`; GCC/Clang `-fstack-protector-strong -D_FORTIFY_SOURCE=2` | Applied globally via `cmake/CompilerFlags.cmake` | **PASS** |

## 3. Residual Risks & Operational Notes

- **TLS Wrapper (`mqtts://` / `https://`):** `TcpTransport` provides the cross-platform TCP byte stream behind `ITransport`; production deployments over untrusted WANs should layer TLS (OpenSSL/Schannel) or tunnel over WireGuard/SSH.
- **SQLite3 Amalgamation:** When `third_party/sqlite3/sqlite3.{c,h}` is not vendored, `TFM_HAS_SQLITE3` falls back to `OFF` (`MemoryCatalogStore` remains active). Drop the official SQLite3 amalgamation into `third_party/sqlite3/` to enable persistent WAL/FTS5 catalog storage.
