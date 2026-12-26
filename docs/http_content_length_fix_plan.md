# Implementation Plan: Distinct `400` vs `413` in `HttpApiRouter::parseContentLength()` (Bug #4)

> Related docs: [codebase_architecture_review.md](codebase_architecture_review.md) | [http_rest_api_plan.md](http_rest_api_plan.md)

## 1. Problem Statement

In [HttpApiRouter.cpp](../libs/MediaCore/HttpApiRouter.cpp#L43-L61), `parseContentLength()` returns a plain `bool` for three distinct failure modes:
1. Empty value (`Content-Length: `)
2. Non-digit characters (`Content-Length: abc`, `Content-Length: -1`, `Content-Length: 99999abc`)
3. Valid unsigned integer exceeding `HttpApiRouter::kMaxBodyBytes` (`65536`)

Its caller at [HttpApiRouter.cpp](../libs/MediaCore/HttpApiRouter.cpp#L215-L220) unconditionally maps `false` to `413 Payload Too Large`, violating RFC 9112 (malformed syntax must return `400 Bad Request`).

---

## 2. Target Design

Replace `bool` with a 3-state internal enum:

```cpp
enum class ContentLenStatus : std::uint8_t {
    Ok = 0U,
    Malformed,
    TooLarge
};

[[nodiscard]] ContentLenStatus parseContentLength(std::string_view val,
                                                  std::size_t& outLen) noexcept {
    const std::string_view t{trimView(val)};
    if (t.empty()) {
        return ContentLenStatus::Malformed;
    }
    for (const char ch : t) {
        if (!tfm::file::isAsciiDigit(ch)) {
            return ContentLenStatus::Malformed;
        }
    }
    std::size_t acc{0U};
    for (const char ch : t) {
        const auto digit{static_cast<std::size_t>(ch - '0')};
        if (acc > (HttpApiRouter::kMaxBodyBytes - digit) / 10U) {
            return ContentLenStatus::TooLarge;
        }
        acc = acc * 10U + digit;
    }
    outLen = acc;
    return ContentLenStatus::Ok;
}
```

Checking all bytes are ASCII digits **before** accumulating ensures `"99999abc"` returns `Malformed` (`400`) instead of `TooLarge` (`413`).

In `HttpApiRouter::parseHttpRequest()`:
```cpp
if (tfm::file::equalsIgnoreCase(name, "content-length")) {
    const ContentLenStatus clStatus{parseContentLength(val, declaredLen)};
    if (clStatus == ContentLenStatus::Malformed) {
        outStatus = 400U;
        return false;
    }
    if (clStatus == ContentLenStatus::TooLarge) {
        outStatus = 413U;
        return false;
    }
    hasContentLen = true;
}
```

---

## 3. Verification Gates & Edge-Case Tests

| Step | Scope | Verification Gate |
| :-: | :--- | :--- |
| **1** | Update `parseContentLength()` and its caller in `libs/MediaCore/HttpApiRouter.cpp` | `MediaCore` compiles cleanly with 0 warnings |
| **2** | Add edge-case assertions in `tests/MediaCoreTests/TestHttpApiRouter.cpp` | Empty, `"abc"`, `"-1"`, `"99999abc"` -> `400`; `"65537"`, `"999999999999"` -> `413`; `"0"` and `"65536"` accepted |
| **3** | Mark Bug #4 *Fixed* in [codebase_architecture_review.md](codebase_architecture_review.md) | `TestMediaCore` passes 100% + static checks pass |
