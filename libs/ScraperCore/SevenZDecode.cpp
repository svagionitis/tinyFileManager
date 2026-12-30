/// @file SevenZDecode.cpp
/// @brief Bounded in-memory .7z decoder wrapper around vendored public-domain LZMA SDK.
#include "SevenZDecode.h"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include <algorithm>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "SubtitleArchive.h"

#if defined(TFM_HAS_LZMASDK)
extern "C" {
#include <7z.h>
#include <7zCrc.h>
#include <7zTypes.h>
}
#endif

namespace tfm::scraper {

#if defined(TFM_HAS_LZMASDK)

namespace {

constexpr std::size_t kMax7zArchiveBytes{16U * 1024U * 1024U};
constexpr std::size_t kMax7zEntries{256U};
constexpr std::size_t kMax7zOutBytes{4U * 1024U * 1024U};
constexpr std::size_t kMaxSdkAllocBytes{32U * 1024U * 1024U};
constexpr std::size_t kMaxNameUnits{1024U};
constexpr std::size_t kAllocMagic{0x375A414C4C4F4331ULL};
constexpr std::size_t kAllocAlign{alignof(std::max_align_t)};

void ensureCrcTable() {
    static std::once_flag once{};
    std::call_once(once, []() {
        CrcGenerateTable();
    });
}

struct alignas(kAllocAlign) AllocHeader final {
    std::size_t size{0U};
    std::size_t magic{0U};
};

struct BoundedAlloc final {
    ISzAlloc vt{};
    std::size_t used{0U};
    std::size_t limit{kMaxSdkAllocBytes};
    bool hitLimit{false};
};

void* boundedAllocFn(ISzAllocPtr p, std::size_t size) noexcept {
    if (size == 0U) {
        return nullptr;
    }
    auto* const self{
        reinterpret_cast<BoundedAlloc*>(const_cast<ISzAlloc*>(p))};
    if (size > (std::numeric_limits<std::size_t>::max() - sizeof(AllocHeader))) {
        self->hitLimit = true;
        return nullptr;
    }
    if ((size > self->limit) || (self->used > (self->limit - size))) {
        self->hitLimit = true;
        return nullptr;
    }
    const std::size_t total{sizeof(AllocHeader) + size};
    void* const raw{std::malloc(total)};
    if (raw == nullptr) {
        self->hitLimit = true;
        return nullptr;
    }
    auto* const hdr{static_cast<AllocHeader*>(raw)};
    hdr->size = size;
    hdr->magic = kAllocMagic;
    self->used += size;
    return static_cast<void*>(static_cast<std::uint8_t*>(raw) + sizeof(AllocHeader));
}

void boundedFreeFn(ISzAllocPtr p, void* addr) noexcept {
    if (addr == nullptr) {
        return;
    }
    auto* const self{
        reinterpret_cast<BoundedAlloc*>(const_cast<ISzAlloc*>(p))};
    void* const raw{static_cast<std::uint8_t*>(addr) - sizeof(AllocHeader)};
    auto* const hdr{static_cast<AllocHeader*>(raw)};
    if (hdr->magic == kAllocMagic) {
        if (self->used >= hdr->size) {
            self->used -= hdr->size;
        } else {
            self->used = 0U;
        }
        hdr->magic = 0U;
    }
    std::free(raw);
}

BoundedAlloc makeBoundedAlloc(std::size_t limit = kMaxSdkAllocBytes) noexcept {
    BoundedAlloc alloc{};
    alloc.vt.Alloc = boundedAllocFn;
    alloc.vt.Free = boundedFreeFn;
    alloc.used = 0U;
    alloc.limit = limit;
    alloc.hitLimit = false;
    return alloc;
}

struct MemLookStream final {
    ILookInStream vt{};
    const std::uint8_t* data{nullptr};
    std::size_t size{0U};
    std::size_t pos{0U};
};

SRes memLookFn(ILookInStreamPtr p, const void** buf, std::size_t* size) noexcept {
    auto* const s{reinterpret_cast<MemLookStream*>(const_cast<ILookInStream*>(p))};
    const std::size_t avail{(s->pos < s->size) ? (s->size - s->pos) : 0U};
    const std::size_t n{std::min(*size, avail)};
    *buf = (n > 0U) ? static_cast<const void*>(s->data + s->pos) : nullptr;
    *size = n;
    return SZ_OK;
}

SRes memSkipFn(ILookInStreamPtr p, std::size_t offset) noexcept {
    auto* const s{reinterpret_cast<MemLookStream*>(const_cast<ILookInStream*>(p))};
    const std::size_t avail{(s->pos < s->size) ? (s->size - s->pos) : 0U};
    if (offset > avail) {
        return SZ_ERROR_INPUT_EOF;
    }
    s->pos += offset;
    return SZ_OK;
}

SRes memReadFn(ILookInStreamPtr p, void* buf, std::size_t* size) noexcept {
    auto* const s{reinterpret_cast<MemLookStream*>(const_cast<ILookInStream*>(p))};
    const std::size_t avail{(s->pos < s->size) ? (s->size - s->pos) : 0U};
    const std::size_t n{std::min(*size, avail)};
    if ((n > 0U) && (buf != nullptr)) {
        std::memcpy(buf, s->data + s->pos, n);
        s->pos += n;
    }
    *size = n;
    return SZ_OK;
}

SRes memSeekFn(ILookInStreamPtr p, Int64* pos, ESzSeek origin) noexcept {
    auto* const s{reinterpret_cast<MemLookStream*>(const_cast<ILookInStream*>(p))};
    std::int64_t base{0};
    if (origin == SZ_SEEK_SET) {
        base = 0;
    } else if (origin == SZ_SEEK_CUR) {
        base = static_cast<std::int64_t>(s->pos);
    } else if (origin == SZ_SEEK_END) {
        base = static_cast<std::int64_t>(s->size);
    } else {
        return SZ_ERROR_PARAM;
    }
    const std::int64_t delta{static_cast<std::int64_t>(*pos)};
    const std::int64_t maxPos{static_cast<std::int64_t>(s->size)};
    if ((delta > 0) && (base > (maxPos - delta))) {
        return SZ_ERROR_INPUT_EOF;
    }
    if ((delta < 0) && (base < -delta)) {
        return SZ_ERROR_PARAM;
    }
    const std::int64_t target{base + delta};
    if ((target < 0) || (target > maxPos)) {
        return SZ_ERROR_INPUT_EOF;
    }
    s->pos = static_cast<std::size_t>(target);
    *pos = static_cast<Int64>(s->pos);
    return SZ_OK;
}

MemLookStream makeMemStream(std::string_view rawBytes) noexcept {
    MemLookStream s{};
    s.vt.Look = memLookFn;
    s.vt.Skip = memSkipFn;
    s.vt.Read = memReadFn;
    s.vt.Seek = memSeekFn;
    s.data = reinterpret_cast<const std::uint8_t*>(rawBytes.data());
    s.size = rawBytes.size();
    s.pos = 0U;
    return s;
}

struct SzDbGuard final {
    CSzArEx db{};
    ISzAllocPtr alloc{nullptr};

    explicit SzDbGuard(ISzAllocPtr a) noexcept : alloc{a} {
        SzArEx_Init(&db);
    }
    ~SzDbGuard() {
        SzArEx_Free(&db, alloc);
    }
    SzDbGuard(const SzDbGuard&) = delete;
    SzDbGuard& operator=(const SzDbGuard&) = delete;
};

struct SzBufGuard final {
    Byte* ptr{nullptr};
    ISzAllocPtr alloc{nullptr};

    explicit SzBufGuard(ISzAllocPtr a) noexcept : alloc{a} {}
    ~SzBufGuard() {
        if ((ptr != nullptr) && (alloc != nullptr)) {
            ISzAlloc_Free(alloc, ptr);
        }
    }
    SzBufGuard(const SzBufGuard&) = delete;
    SzBufGuard& operator=(const SzBufGuard&) = delete;
};

[[nodiscard]] SevenZError mapOpenError(SRes res, const BoundedAlloc& alloc) noexcept {
    if (alloc.hitLimit) {
        return SevenZError::AllocLimit;
    }
    if (res == SZ_ERROR_MEM) {
        return SevenZError::AllocLimit;
    }
    if (res == SZ_ERROR_UNSUPPORTED) {
        return SevenZError::UnsupportedCodec;
    }
    return SevenZError::InvalidArchive;
}

void appendUtf8(std::uint32_t cp, std::string& out) {
    if (cp <= 0x7FU) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFU) {
        out.push_back(static_cast<char>(0xC0U | (cp >> 6U)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else if (cp <= 0xFFFFU) {
        out.push_back(static_cast<char>(0xE0U | (cp >> 12U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else if (cp <= 0x10FFFFU) {
        out.push_back(static_cast<char>(0xF0U | (cp >> 18U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 12U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    }
}

[[nodiscard]] bool utf16ToUtf8(const std::uint16_t* units,
                               std::size_t count,
                               std::string& out) {
    out.clear();
    if ((units == nullptr) || (count == 0U)) {
        return false;
    }
    // Strip trailing NUL terminator if present.
    std::size_t len{count};
    if (units[len - 1U] == 0U) {
        --len;
    }
    out.reserve(len);
    for (std::size_t i{0U}; i < len; ++i) {
        const std::uint16_t u{units[i]};
        if (u == 0U) {
            out.clear();
            return false;
        }
        if ((u >= 0xD800U) && (u <= 0xDBFFU)) {
            if ((i + 1U) >= len) {
                out.clear();
                return false;
            }
            const std::uint16_t lo{units[i + 1U]};
            if ((lo < 0xDC00U) || (lo > 0xDFFFU)) {
                out.clear();
                return false;
            }
            const std::uint32_t cp{
                0x10000U +
                ((static_cast<std::uint32_t>(u - 0xD800U) << 10U) |
                 static_cast<std::uint32_t>(lo - 0xDC00U))};
            appendUtf8(cp, out);
            ++i;
            continue;
        }
        if ((u >= 0xDC00U) && (u <= 0xDFFFU)) {
            out.clear();
            return false;
        }
        appendUtf8(static_cast<std::uint32_t>(u), out);
    }
    return !out.empty();
}

} // namespace

SevenZError list7zEntries(std::string_view rawBytes,
                          std::vector<ArchiveEntry>& outEntries) {
    outEntries.clear();
    if (rawBytes.empty()) {
        return SevenZError::InvalidArchive;
    }
    if (rawBytes.size() > kMax7zArchiveBytes) {
        return SevenZError::InputTooLarge;
    }
    if (sniffArchiveKind(rawBytes) != ArchiveKind::SevenZ) {
        return SevenZError::InvalidArchive;
    }

    ensureCrcTable();
    BoundedAlloc alloc{makeBoundedAlloc()};
    MemLookStream stream{makeMemStream(rawBytes)};
    SzDbGuard guard{&alloc.vt};

    const SRes openRes{SzArEx_Open(&guard.db, &stream.vt, &alloc.vt, &alloc.vt)};
    if (openRes != SZ_OK) {
        return mapOpenError(openRes, alloc);
    }

    std::vector<std::uint16_t> nameBuf{};
    for (UInt32 i{0U}; i < guard.db.NumFiles; ++i) {
        if (outEntries.size() >= kMax7zEntries) {
            break;
        }
        if (SzArEx_IsDir(&guard.db, i) != 0) {
            continue;
        }
        const std::size_t nameLen{SzArEx_GetFileNameUtf16(&guard.db, i, nullptr)};
        if ((nameLen == 0U) || (nameLen > kMaxNameUnits)) {
            continue;
        }
        nameBuf.resize(nameLen);
        (void)SzArEx_GetFileNameUtf16(&guard.db, i, nameBuf.data());
        std::string utf8Name{};
        if (!utf16ToUtf8(nameBuf.data(), nameLen, utf8Name)) {
            continue;
        }
        if (!isSafeArchiveEntry(utf8Name)) {
            continue;
        }
        const UInt64 uncomp{SzArEx_GetFileSize(&guard.db, i)};
        if (uncomp > static_cast<UInt64>(std::numeric_limits<std::uint32_t>::max())) {
            continue;
        }
        ArchiveEntry entry{};
        entry.index = static_cast<std::size_t>(i);
        entry.name = std::move(utf8Name);
        entry.uncompSize = static_cast<std::uint32_t>(uncomp);
        entry.encrypted = false;
        entry.isSubtitle = isSubtitleFileName(entry.name);
        outEntries.push_back(std::move(entry));
    }
    return SevenZError::Ok;
}

SevenZError extract7zEntry(std::string_view rawBytes,
                           std::size_t entryIndex,
                           std::size_t maxOutBytes,
                           std::vector<std::uint8_t>& outBytes) {
    outBytes.clear();
    if (rawBytes.empty()) {
        return SevenZError::InvalidArchive;
    }
    if (rawBytes.size() > kMax7zArchiveBytes) {
        return SevenZError::InputTooLarge;
    }
    if (sniffArchiveKind(rawBytes) != ArchiveKind::SevenZ) {
        return SevenZError::InvalidArchive;
    }
    const std::size_t effMax{std::min(maxOutBytes, kMax7zOutBytes)};
    if (effMax == 0U) {
        return SevenZError::OutputTooLarge;
    }

    ensureCrcTable();
    BoundedAlloc alloc{makeBoundedAlloc()};
    MemLookStream stream{makeMemStream(rawBytes)};
    SzDbGuard guard{&alloc.vt};

    const SRes openRes{SzArEx_Open(&guard.db, &stream.vt, &alloc.vt, &alloc.vt)};
    if (openRes != SZ_OK) {
        return mapOpenError(openRes, alloc);
    }
    if (entryIndex >= static_cast<std::size_t>(guard.db.NumFiles)) {
        return SevenZError::EntryNotFound;
    }
    const auto fileIdx{static_cast<UInt32>(entryIndex)};
    if (SzArEx_IsDir(&guard.db, fileIdx) != 0) {
        return SevenZError::EntryNotFound;
    }

    const std::size_t nameLen{SzArEx_GetFileNameUtf16(&guard.db, fileIdx, nullptr)};
    if ((nameLen == 0U) || (nameLen > kMaxNameUnits)) {
        return SevenZError::EntryNotFound;
    }
    std::vector<std::uint16_t> nameBuf(nameLen, 0U);
    (void)SzArEx_GetFileNameUtf16(&guard.db, fileIdx, nameBuf.data());
    std::string utf8Name{};
    if (!utf16ToUtf8(nameBuf.data(), nameLen, utf8Name) || !isSafeArchiveEntry(utf8Name)) {
        return SevenZError::EntryNotFound;
    }

    const UInt64 declaredSize{SzArEx_GetFileSize(&guard.db, fileIdx)};
    if (declaredSize > static_cast<UInt64>(effMax)) {
        return SevenZError::OutputTooLarge;
    }

    UInt32 blockIndex{0xFFFFFFFFU};
    SzBufGuard outBuf{&alloc.vt};
    std::size_t outBufSize{0U};
    std::size_t offset{0U};
    std::size_t processed{0U};
    const SRes extRes{SzArEx_Extract(
        &guard.db,
        &stream.vt,
        fileIdx,
        &blockIndex,
        &outBuf.ptr,
        &outBufSize,
        &offset,
        &processed,
        &alloc.vt,
        &alloc.vt)};
    if (extRes != SZ_OK) {
        return mapOpenError(extRes, alloc);
    }
    if (processed > effMax) {
        return SevenZError::OutputTooLarge;
    }
    if ((processed > 0U) && ((outBuf.ptr == nullptr) || (offset > outBufSize) ||
                             (processed > (outBufSize - offset)))) {
        return SevenZError::InvalidArchive;
    }
    outBytes.resize(processed);
    if (processed > 0U) {
        std::memcpy(outBytes.data(), outBuf.ptr + offset, processed);
    }
    return SevenZError::Ok;
}

bool extractBest7zSub(std::string_view rawBytes,
                      const ArchiveSelectQuery& query,
                      std::size_t maxOutBytes,
                      std::string& outText,
                      std::string* outEntryName) {
    outText.clear();
    if (outEntryName != nullptr) {
        outEntryName->clear();
    }
    std::vector<ArchiveEntry> entries{};
    if (list7zEntries(rawBytes, entries) != SevenZError::Ok) {
        return false;
    }
    const std::int32_t best{selectBestEntry(entries, query)};
    if (best < 0) {
        return false;
    }
    const ArchiveEntry& chosen{entries[static_cast<std::size_t>(best)]};
    std::vector<std::uint8_t> rawOut{};
    if (extract7zEntry(rawBytes, chosen.index, maxOutBytes, rawOut) != SevenZError::Ok) {
        return false;
    }
    std::string text{};
    text.reserve(rawOut.size());
    for (const std::uint8_t b : rawOut) {
        if (b == 0U) {
            return false;
        }
        text.push_back(static_cast<char>(b));
    }
    outText = std::move(text);
    if (outEntryName != nullptr) {
        *outEntryName = chosen.name;
    }
    return true;
}

#else

SevenZError list7zEntries(std::string_view /*rawBytes*/,
                          std::vector<ArchiveEntry>& outEntries) {
    outEntries.clear();
    return SevenZError::Unavailable;
}

SevenZError extract7zEntry(std::string_view /*rawBytes*/,
                           std::size_t /*entryIndex*/,
                           std::size_t /*maxOutBytes*/,
                           std::vector<std::uint8_t>& outBytes) {
    outBytes.clear();
    return SevenZError::Unavailable;
}

bool extractBest7zSub(std::string_view /*rawBytes*/,
                      const ArchiveSelectQuery& /*query*/,
                      std::size_t /*maxOutBytes*/,
                      std::string& outText,
                      std::string* outEntryName) {
    outText.clear();
    if (outEntryName != nullptr) {
        outEntryName->clear();
    }
    return false;
}

#endif

} // namespace tfm::scraper
