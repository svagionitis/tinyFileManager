---
name: security-audit
description: >-
  Use this skill to audit network services (MQTT sync, HTTP scrapers) and binary/text parsers (NFO XML, JSON, MQTT packets, renamer templates) for untrusted-input bounds, integer overflows, path traversal, credential leaks, and noexcept heap allocations.
---

# Security & Untrusted-Input Audit

Use this skill when auditing or hardening network-facing code (`libs/ScraperCore`, `libs/SyncCore`) or file/media parsers (`libs/FileCore`, `libs/MediaCore`).

---

## 1. Audit Checklist

### A. Untrusted Input & Parser Safety
- [ ] **Bounded Recursion:** Every recursive parser enforces an explicit maximum depth *inside* the recursive function itself (not only at the caller).
- [ ] **No `std::regex` on Untrusted Payloads:** Verify `std::regex` is not invoked on network, XML/SOAP, HTTP, or serial inputs (prevents `libstdc++` stack overflow).
- [ ] **Hidden Recursion:** Check mutual recursion, recursive `std::function` lambdas, and visitor/virtual dispatch chains for depth limits.
- [ ] **Bounds & Integer Overflow:** Check length/offset arithmetic (MQTT variable-length integers, HTTP `Content-Length`, file chunk offsets) for wraparound before buffer slicing or indexing (`INT31-C`).
- [ ] **Path Traversal:** Verify sync manifests, NFO artwork paths, and renamer outputs reject `..`, null bytes, and escapes outside configured data source roots.
- [ ] **Character Safety:** Verify protocol token parsing uses locale-independent ASCII helpers (`toLowerAscii`, `equalsIgnoreCaseAscii`) rather than `<cctype>` on signed `char` (`STR37-C`).

### B. Real-Time & Denial-of-Service Resilience
- [ ] **Zero-Heap `noexcept` Paths (`ERR55-CPP`):** Confirm `noexcept` receive, framing (`MqttCodec`), and classifier functions perform zero heap allocations (`std::string`, `std::vector`, `new`, `std::make_unique`).
- [ ] **Bounded Queues & Buffers:** Confirm inbound ring buffers and outbound pacing queues enforce hard capacity caps under flood conditions.
- [ ] **Hot-Path Complexity:** Flag $O(n^2)$ scans or linear erasures over untrusted element lists.

### C. Credentials, Auth & Network Hardening
- [ ] **No Plain-Text Secret Leaks:** Confirm passwords, digest nonces, tokens, and auth headers are never logged, serialized into diagnostic dumps, or echoed in unauthenticated API responses.
- [ ] **Auth & Validation Ordering:** Confirm input size limits, host/origin checks, and authentication gates execute *before* expensive XML/SOAP or media parsing.
- [ ] **Safe Defaults & Hardening Docs:** If a service can run unauthenticated on private networks, ensure a visible startup warning is logged and hardening options are documented.

---

## 2. Reporting Format

Group findings by severity with exact relative file paths and line numbers:
- **Blocking:** Exploitable crash/stack overflow, integer overflow, memory safety bug, `noexcept` heap allocation, or credential leak.
- **Suggestion:** Missing defense-in-depth limit, suboptimal validation order, or missing negative security test.
- **Nit:** Logging clarity or minor hardening doc gap.
