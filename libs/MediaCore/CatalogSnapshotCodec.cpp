/// @file CatalogSnapshotCodec.cpp
/// @brief Implementation of versioned, SHA-256-verified `TFMSNAP1` catalog snapshot codec.
#include "CatalogSnapshotCodec.h"

#include <cstddef>
#include <cstdint>

#include <array>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ContentHasher.h"
#include "FileClassifier.h"
#include "FileValueObjects.h"

namespace tfm::media {

namespace {

constexpr std::array<std::uint8_t, 8U> kMagic{'T', 'F', 'M', 'S', 'N', 'A', 'P', '1'};
constexpr std::size_t kSha256Bytes{32U};
constexpr std::size_t kMaxListItems{4096U};

class BinWriter final {
public:
    explicit BinWriter(std::vector<std::uint8_t>& out) noexcept : out_{out} {}

    void writeU8(std::uint8_t v) { out_.push_back(v); }

    void writeU16(std::uint16_t v) {
        out_.push_back(static_cast<std::uint8_t>(v & 0xFFU));
        out_.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    }

    void writeU32(std::uint32_t v) {
        for (std::size_t i{0U}; i < 4U; ++i) {
            out_.push_back(static_cast<std::uint8_t>((v >> (i * 8U)) & 0xFFU));
        }
    }

    void writeU64(std::uint64_t v) {
        for (std::size_t i{0U}; i < 8U; ++i) {
            out_.push_back(static_cast<std::uint8_t>((v >> (i * 8U)) & 0xFFU));
        }
    }

    void writeI64(std::int64_t v) { writeU64(static_cast<std::uint64_t>(v)); }

    void writeFloat(float v) {
        std::uint32_t bits{0U};
        std::memcpy(&bits, &v, sizeof(bits));
        writeU32(bits);
    }

    void writeDouble(double v) {
        std::uint64_t bits{0U};
        std::memcpy(&bits, &v, sizeof(bits));
        writeU64(bits);
    }

    bool writeStr(std::string_view s) {
        if (s.size() > CatalogSnapshotCodec::kMaxStringBytes) {
            return false;
        }
        writeU32(static_cast<std::uint32_t>(s.size()));
        for (const char ch : s) {
            out_.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
        }
        return true;
    }

    bool writeStrList(const std::vector<std::string>& items) {
        if (items.size() > kMaxListItems) {
            return false;
        }
        writeU32(static_cast<std::uint32_t>(items.size()));
        for (const std::string& s : items) {
            if (!writeStr(s)) {
                return false;
            }
        }
        return true;
    }

    bool writeRatings(const std::vector<RatingEntry>& ratings) {
        if (ratings.size() > kMaxListItems) {
            return false;
        }
        writeU32(static_cast<std::uint32_t>(ratings.size()));
        for (const RatingEntry& r : ratings) {
            if (!writeStr(r.source)) {
                return false;
            }
            writeU32(r.votes);
            writeU8(r.score.has_value() ? 1U : 0U);
            if (r.score.has_value()) {
                writeFloat(r.score->value());
            }
            writeU8(r.isDefault ? 1U : 0U);
        }
        return true;
    }

    bool writeMediaFile(const MediaFile& mf) {
        if (!writeStr(mf.relativePath)) {
            return false;
        }
        writeU64(mf.size.value());
        writeI64(mf.mtime.value());
        writeU8(static_cast<std::uint8_t>(mf.kind));
        writeU64(mf.tech.durationMs);
        if (!writeStr(mf.tech.container) || !writeStr(mf.tech.videoCodec) ||
            !writeStr(mf.tech.audioCodec)) {
            return false;
        }
        writeU32(mf.tech.width);
        writeU32(mf.tech.height);
        writeU8(mf.tech.audioChannels);
        writeU8(mf.tech.videoBitDepth);
        writeU8(static_cast<std::uint8_t>(mf.tech.hdrFormat));
        writeU32(mf.tech.sampleRateHz);
        writeU32(mf.tech.bitrateKbps);
        writeU32(mf.tech.overallBitrateKbps);
        writeDouble(mf.tech.frameRateFps);
        writeDouble(mf.tech.aspectRatio);
        writeU8(static_cast<std::uint8_t>(mf.tech.stereo3D));
        writeU8(static_cast<std::uint8_t>(mf.tech.discFormat));
        if (!writeStr(mf.tech.discMainStream)) {
            return false;
        }
        if (mf.tech.audioStreams.size() > CatalogSnapshotCodec::kMaxStreamsPerKind ||
            mf.tech.subtitleStreams.size() > CatalogSnapshotCodec::kMaxStreamsPerKind) {
            return false;
        }
        writeU32(static_cast<std::uint32_t>(mf.tech.audioStreams.size()));
        for (const AudioStreamInfo& a : mf.tech.audioStreams) {
            if (!writeStr(a.codec) || !writeStr(a.language) || !writeStr(a.title)) {
                return false;
            }
            writeU32(a.sampleRateHz);
            writeU32(a.bitrateKbps);
            writeU8(a.channels);
            const std::uint8_t flags{static_cast<std::uint8_t>(
                (a.isDefault ? 1U : 0U) | (a.isForced ? 2U : 0U) | (a.hasAtmos ? 4U : 0U))};
            writeU8(flags);
        }
        writeU32(static_cast<std::uint32_t>(mf.tech.subtitleStreams.size()));
        for (const SubtitleStreamInfo& s : mf.tech.subtitleStreams) {
            if (!writeStr(s.codec) || !writeStr(s.language) || !writeStr(s.title)) {
                return false;
            }
            const std::uint8_t flags{static_cast<std::uint8_t>(
                (s.isDefault ? 1U : 0U) | (s.isForced ? 2U : 0U) |
                (s.isHearingImpaired ? 4U : 0U))};
            writeU8(flags);
        }
        return true;
    }

private:
    std::vector<std::uint8_t>& out_;
};

class BinReader final {
public:
    BinReader(const std::uint8_t* data, std::size_t len) noexcept
        : data_{data}, len_{len} {}

    [[nodiscard]] std::size_t remaining() const noexcept { return len_ - pos_; }

    [[nodiscard]] bool readU8(std::uint8_t& out) noexcept {
        if (remaining() < 1U) {
            return false;
        }
        out = data_[pos_++];
        return true;
    }

    [[nodiscard]] bool readU16(std::uint16_t& out) noexcept {
        if (remaining() < 2U) {
            return false;
        }
        out = static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(data_[pos_]) |
            static_cast<std::uint16_t>(static_cast<std::uint16_t>(data_[pos_ + 1U]) << 8U));
        pos_ += 2U;
        return true;
    }

    [[nodiscard]] bool readU32(std::uint32_t& out) noexcept {
        if (remaining() < 4U) {
            return false;
        }
        std::uint32_t acc{0U};
        for (std::size_t i{0U}; i < 4U; ++i) {
            acc |= (static_cast<std::uint32_t>(data_[pos_ + i]) << (i * 8U));
        }
        pos_ += 4U;
        out = acc;
        return true;
    }

    [[nodiscard]] bool readU64(std::uint64_t& out) noexcept {
        if (remaining() < 8U) {
            return false;
        }
        std::uint64_t acc{0U};
        for (std::size_t i{0U}; i < 8U; ++i) {
            acc |= (static_cast<std::uint64_t>(data_[pos_ + i]) << (i * 8U));
        }
        pos_ += 8U;
        out = acc;
        return true;
    }

    [[nodiscard]] bool readI64(std::int64_t& out) noexcept {
        std::uint64_t u{0U};
        if (!readU64(u)) {
            return false;
        }
        out = static_cast<std::int64_t>(u);
        return true;
    }

    [[nodiscard]] bool readFloat(float& out) noexcept {
        std::uint32_t bits{0U};
        if (!readU32(bits)) {
            return false;
        }
        std::memcpy(&out, &bits, sizeof(out));
        return true;
    }

    [[nodiscard]] bool readDouble(double& out) noexcept {
        std::uint64_t bits{0U};
        if (!readU64(bits)) {
            return false;
        }
        std::memcpy(&out, &bits, sizeof(out));
        return true;
    }

    [[nodiscard]] bool readStr(std::string& out) {
        std::uint32_t sz{0U};
        if (!readU32(sz) || sz > CatalogSnapshotCodec::kMaxStringBytes || remaining() < sz) {
            return false;
        }
        out.assign(reinterpret_cast<const char*>(data_ + pos_), sz);
        pos_ += sz;
        return true;
    }

    [[nodiscard]] bool readStrList(std::vector<std::string>& out) {
        std::uint32_t count{0U};
        if (!readU32(count) || count > kMaxListItems) {
            return false;
        }
        out.clear();
        out.reserve(count);
        for (std::uint32_t i{0U}; i < count; ++i) {
            std::string s{};
            if (!readStr(s)) {
                return false;
            }
            out.push_back(std::move(s));
        }
        return true;
    }

    [[nodiscard]] bool readRatings(std::vector<RatingEntry>& out) {
        std::uint32_t count{0U};
        if (!readU32(count) || count > kMaxListItems) {
            return false;
        }
        out.clear();
        out.reserve(count);
        for (std::uint32_t i{0U}; i < count; ++i) {
            RatingEntry r{};
            std::uint8_t hasScore{0U};
            std::uint8_t isDef{0U};
            if (!readStr(r.source) || !readU32(r.votes) || !readU8(hasScore)) {
                return false;
            }
            if (hasScore != 0U) {
                float val{0.0F};
                if (!readFloat(val)) {
                    return false;
                }
                r.score = RatingScore::create(val);
            }
            if (!readU8(isDef)) {
                return false;
            }
            r.isDefault = (isDef != 0U);
            out.push_back(std::move(r));
        }
        return true;
    }

    [[nodiscard]] bool readMediaFile(MediaFile& mf) {
        std::uint64_t sz{0U};
        std::int64_t mt{0};
        std::uint8_t kindRaw{0U};
        std::uint8_t hdrRaw{0U};
        std::uint8_t s3dRaw{0U};
        std::uint8_t discRaw{0U};
        if (!readStr(mf.relativePath) || !readU64(sz) || !readI64(mt) || !readU8(kindRaw)) {
            return false;
        }
        mf.size = tfm::file::FileSize{sz};
        mf.mtime = tfm::file::FileTimestamp{mt};
        mf.kind = static_cast<tfm::file::MediaFileKind>(kindRaw);
        if (!readU64(mf.tech.durationMs) || !readStr(mf.tech.container) ||
            !readStr(mf.tech.videoCodec) || !readStr(mf.tech.audioCodec) ||
            !readU32(mf.tech.width) || !readU32(mf.tech.height) ||
            !readU8(mf.tech.audioChannels) || !readU8(mf.tech.videoBitDepth) ||
            !readU8(hdrRaw) || !readU32(mf.tech.sampleRateHz) ||
            !readU32(mf.tech.bitrateKbps) || !readU32(mf.tech.overallBitrateKbps) ||
            !readDouble(mf.tech.frameRateFps) || !readDouble(mf.tech.aspectRatio) ||
            !readU8(s3dRaw) || !readU8(discRaw) || !readStr(mf.tech.discMainStream)) {
            return false;
        }
        if (hdrRaw > static_cast<std::uint8_t>(HdrFormat::DolbyVision) ||
            s3dRaw > static_cast<std::uint8_t>(Stereo3DFormat::Mvc) ||
            discRaw > static_cast<std::uint8_t>(DiscFormat::IsoImage)) {
            return false;
        }
        mf.tech.hdrFormat = static_cast<HdrFormat>(hdrRaw);
        mf.tech.stereo3D = static_cast<Stereo3DFormat>(s3dRaw);
        mf.tech.discFormat = static_cast<DiscFormat>(discRaw);

        std::uint32_t audioCount{0U};
        if (!readU32(audioCount) || audioCount > CatalogSnapshotCodec::kMaxStreamsPerKind) {
            return false;
        }
        mf.tech.audioStreams.clear();
        mf.tech.audioStreams.reserve(audioCount);
        for (std::uint32_t i{0U}; i < audioCount; ++i) {
            AudioStreamInfo a{};
            std::uint8_t flags{0U};
            if (!readStr(a.codec) || !readStr(a.language) || !readStr(a.title) ||
                !readU32(a.sampleRateHz) || !readU32(a.bitrateKbps) || !readU8(a.channels) ||
                !readU8(flags)) {
                return false;
            }
            a.isDefault = (flags & 1U) != 0U;
            a.isForced = (flags & 2U) != 0U;
            a.hasAtmos = (flags & 4U) != 0U;
            mf.tech.audioStreams.push_back(std::move(a));
        }

        std::uint32_t subCount{0U};
        if (!readU32(subCount) || subCount > CatalogSnapshotCodec::kMaxStreamsPerKind) {
            return false;
        }
        mf.tech.subtitleStreams.clear();
        mf.tech.subtitleStreams.reserve(subCount);
        for (std::uint32_t i{0U}; i < subCount; ++i) {
            SubtitleStreamInfo s{};
            std::uint8_t flags{0U};
            if (!readStr(s.codec) || !readStr(s.language) || !readStr(s.title) ||
                !readU8(flags)) {
                return false;
            }
            s.isDefault = (flags & 1U) != 0U;
            s.isForced = (flags & 2U) != 0U;
            s.isHearingImpaired = (flags & 4U) != 0U;
            mf.tech.subtitleStreams.push_back(std::move(s));
        }
        return true;
    }

private:
    const std::uint8_t* data_{nullptr};
    std::size_t len_{0U};
    std::size_t pos_{0U};
};

std::string primaryVideoKey(const Movie& m) {
    for (const MediaFile& f : m.files) {
        if (f.kind == tfm::file::MediaFileKind::Video) {
            return f.relativePath;
        }
    }
    if (!m.files.empty()) {
        return m.files.front().relativePath;
    }
    return m.title;
}

} // namespace

bool CatalogSnapshotCodec::encode(const SourceCatalogSnapshot& snap,
                                  std::vector<std::uint8_t>& outBytes) {
    outBytes.clear();
    if (snap.files.size() > kMaxEntries || snap.movies.size() > kMaxEntries ||
        snap.shows.size() > kMaxEntries || snap.songs.size() > kMaxEntries) {
        return false;
    }

    for (const std::uint8_t b : kMagic) {
        outBytes.push_back(b);
    }

    BinWriter w{outBytes};
    w.writeU32(kFormatVersion);
    w.writeU64(snap.sourceId.value());
    w.writeU8(static_cast<std::uint8_t>(snap.kind));
    w.writeI64(snap.savedEpochMs);

    // 1. ScannedEntry files
    w.writeU32(static_cast<std::uint32_t>(snap.files.size()));
    for (const tfm::file::ScannedEntry& e : snap.files) {
        if (!w.writeStr(e.path.view())) {
            return false;
        }
        w.writeU64(e.stat.sizeBytes);
        w.writeI64(e.stat.mtimeMs);
        w.writeU8(e.stat.isDirectory ? 1U : 0U);
        w.writeU64(e.stat.deviceId);
        w.writeU64(e.stat.fileId);
        w.writeU8(static_cast<std::uint8_t>(e.kind));
    }

    // 2. Movies
    w.writeU32(static_cast<std::uint32_t>(snap.movies.size()));
    for (const Movie& m : snap.movies) {
        w.writeU64(m.id.value());
        w.writeU64(m.sourceId.value());
        if (!w.writeStr(m.title) || !w.writeStr(m.plot) || !w.writeStr(m.setName)) {
            return false;
        }
        w.writeU16(m.year.has_value() ? m.year->value() : std::uint16_t{0U});
        w.writeU16(m.runtime.has_value() ? m.runtime->value() : std::uint16_t{0U});
        w.writeU32(m.playCount);
        w.writeU8(m.watched ? 1U : 0U);
        if (!w.writeStrList(m.genres) || !w.writeStrList(m.tags) || !w.writeRatings(m.ratings)) {
            return false;
        }
        if (m.files.size() > kMaxListItems) {
            return false;
        }
        w.writeU32(static_cast<std::uint32_t>(m.files.size()));
        for (const MediaFile& mf : m.files) {
            if (!w.writeMediaFile(mf)) {
                return false;
            }
        }
        // v3 rich movie fields.
        if (!w.writeStr(m.certification) || !w.writeStrList(m.studios) ||
            !w.writeStrList(m.countries) || !w.writeStrList(m.spokenLanguages) ||
            !w.writeStr(m.premiered) || !w.writeStr(m.dateAdded) ||
            !w.writeStr(m.customEdition) || !w.writeStrList(m.writers) ||
            !w.writeStrList(m.producers) || !w.writeStr(m.trailerUrl) ||
            !w.writeStr(m.note)) {
            return false;
        }
        w.writeU8(static_cast<std::uint8_t>(m.edition));
        w.writeU8(static_cast<std::uint8_t>(m.mediaSource));
        w.writeU16(m.top250);
        const std::uint8_t flags{
            static_cast<std::uint8_t>((m.lockData ? 1U : 0U) |
                                      (m.is3D ? 2U : 0U) |
                                      (m.isOffline ? 4U : 0U))};
        w.writeU8(flags);
    }

    // 3. TV Shows
    w.writeU32(static_cast<std::uint32_t>(snap.shows.size()));
    for (const TvShow& s : snap.shows) {
        w.writeU64(s.id.value());
        w.writeU64(s.sourceId.value());
        if (!w.writeStr(s.title) || !w.writeStr(s.status)) {
            return false;
        }
        w.writeU16(s.year.has_value() ? s.year->value() : std::uint16_t{0U});
        if (!w.writeStrList(s.genres) || !w.writeStrList(s.tags) || !w.writeRatings(s.ratings)) {
            return false;
        }
        if (s.seasons.size() > kMaxListItems) {
            return false;
        }
        w.writeU32(static_cast<std::uint32_t>(s.seasons.size()));
        for (const Season& sea : s.seasons) {
            w.writeU16(sea.seasonNumber);
            if (!w.writeStr(sea.name) || sea.episodes.size() > kMaxListItems) {
                return false;
            }
            w.writeU32(static_cast<std::uint32_t>(sea.episodes.size()));
            for (const Episode& ep : sea.episodes) {
                w.writeU16(ep.seasonNumber);
                w.writeU16(ep.episodeNumber);
                if (!w.writeStr(ep.title)) {
                    return false;
                }
                w.writeU8(ep.watched ? 1U : 0U);
                w.writeU8(ep.rating.has_value() ? 1U : 0U);
                if (ep.rating.has_value()) {
                    w.writeFloat(ep.rating->value());
                }
            }
        }
        // v3 rich TV show fields.
        if (!w.writeStr(s.certification) || !w.writeStrList(s.studios) ||
            !w.writeStrList(s.countries) || !w.writeStrList(s.spokenLanguages) ||
            !w.writeStr(s.premiered) || !w.writeStr(s.dateAdded) ||
            !w.writeStr(s.trailerUrl) || !w.writeStr(s.note)) {
            return false;
        }
        w.writeU8(s.lockData ? 1U : 0U);
    }

    // 4. Songs
    w.writeU32(static_cast<std::uint32_t>(snap.songs.size()));
    for (const Song& sg : snap.songs) {
        w.writeU64(sg.id.value());
        w.writeU64(sg.sourceId.value());
        if (!w.writeStr(sg.artistName) || !w.writeStr(sg.albumTitle) || !w.writeStr(sg.title)) {
            return false;
        }
        w.writeU16(sg.trackNumber.has_value() ? sg.trackNumber->value() : std::uint16_t{0U});
        w.writeU32(sg.durationSec);
        w.writeU32(sg.playCount);
        w.writeU8(sg.rating.has_value() ? 1U : 0U);
        if (sg.rating.has_value()) {
            w.writeFloat(sg.rating->value());
        }
        if (!w.writeStrList(sg.genres) || !w.writeStrList(sg.tags) || !w.writeMediaFile(sg.file)) {
            return false;
        }
    }

    // Trailing 32-byte SHA-256 digest over entire payload.
    tfm::file::ContentHasher hasher{};
    hasher.update(outBytes.data(), outBytes.size());
    const tfm::file::ContentHash digest{hasher.finalize()};
    const auto& rawDigest{digest.bytes()};
    outBytes.insert(outBytes.end(), rawDigest.begin(), rawDigest.end());
    return true;
}

bool CatalogSnapshotCodec::decode(const std::vector<std::uint8_t>& bytes,
                                  SourceCatalogSnapshot& outSnap) {
    outSnap = SourceCatalogSnapshot{};
    if (bytes.size() < kMagic.size() + kSha256Bytes + 4U) {
        return false;
    }
    for (std::size_t i{0U}; i < kMagic.size(); ++i) {
        if (bytes[i] != kMagic[i]) {
            return false;
        }
    }

    const std::size_t payloadLen{bytes.size() - kSha256Bytes};
    tfm::file::ContentHasher hasher{};
    hasher.update(bytes.data(), payloadLen);
    const auto expected{hasher.finalize().bytes()};
    for (std::size_t i{0U}; i < kSha256Bytes; ++i) {
        if (bytes[payloadLen + i] != expected[i]) {
            return false;
        }
    }

    BinReader r{bytes.data() + kMagic.size(), payloadLen - kMagic.size()};
    std::uint32_t ver{0U};
    std::uint64_t srcId{0U};
    std::uint8_t kindRaw{0U};
    if (!r.readU32(ver) || (ver < 2U) || (ver > kFormatVersion) || !r.readU64(srcId) ||
        !r.readU8(kindRaw) || !r.readI64(outSnap.savedEpochMs)) {
        return false;
    }
    outSnap.sourceId = MediaId{srcId};
    outSnap.kind = static_cast<DataSourceKind>(kindRaw);

    // 1. ScannedEntry files
    std::uint32_t fileCount{0U};
    if (!r.readU32(fileCount) || fileCount > kMaxEntries) {
        return false;
    }
    outSnap.files.reserve(fileCount);
    for (std::uint32_t i{0U}; i < fileCount; ++i) {
        std::string relStr{};
        tfm::file::FileStat st{};
        std::uint8_t isDir{0U};
        std::uint8_t fKind{0U};
        if (!r.readStr(relStr) || !r.readU64(st.sizeBytes) || !r.readI64(st.mtimeMs) ||
            !r.readU8(isDir) || !r.readU64(st.deviceId) || !r.readU64(st.fileId) ||
            !r.readU8(fKind)) {
            return false;
        }
        const auto rel{tfm::file::RelativePath::create(relStr)};
        if (!rel.has_value()) {
            return false;
        }
        st.isDirectory = (isDir != 0U);
        outSnap.files.push_back(
            tfm::file::ScannedEntry{*rel, st, static_cast<tfm::file::MediaFileKind>(fKind)});
    }

    // 2. Movies
    std::uint32_t movieCount{0U};
    if (!r.readU32(movieCount) || movieCount > kMaxEntries) {
        return false;
    }
    outSnap.movies.reserve(movieCount);
    for (std::uint32_t i{0U}; i < movieCount; ++i) {
        Movie m{};
        std::uint64_t mid{0U};
        std::uint64_t mSrc{0U};
        std::uint16_t yr{0U};
        std::uint16_t rt{0U};
        std::uint8_t wt{0U};
        std::uint32_t mfCount{0U};
        if (!r.readU64(mid) || !r.readU64(mSrc) || !r.readStr(m.title) || !r.readStr(m.plot) ||
            !r.readStr(m.setName) || !r.readU16(yr) || !r.readU16(rt) || !r.readU32(m.playCount) ||
            !r.readU8(wt) || !r.readStrList(m.genres) || !r.readStrList(m.tags) ||
            !r.readRatings(m.ratings) || !r.readU32(mfCount) || mfCount > kMaxListItems) {
            return false;
        }
        m.id = MediaId{mid};
        m.sourceId = MediaId{mSrc};
        if (yr != 0U) {
            m.year = ReleaseYear::create(yr);
        }
        if (rt != 0U) {
            m.runtime = RuntimeMinutes::create(rt);
        }
        m.watched = (wt != 0U);
        m.files.reserve(mfCount);
        for (std::uint32_t j{0U}; j < mfCount; ++j) {
            MediaFile mf{};
            if (!r.readMediaFile(mf)) {
                return false;
            }
            m.files.push_back(std::move(mf));
        }
        if (ver >= 3U) {
            std::uint8_t edRaw{0U};
            std::uint8_t srcRaw{0U};
            std::uint8_t flags{0U};
            if (!r.readStr(m.certification) || !r.readStrList(m.studios) ||
                !r.readStrList(m.countries) || !r.readStrList(m.spokenLanguages) ||
                !r.readStr(m.premiered) || !r.readStr(m.dateAdded) ||
                !r.readStr(m.customEdition) || !r.readStrList(m.writers) ||
                !r.readStrList(m.producers) || !r.readStr(m.trailerUrl) ||
                !r.readStr(m.note) || !r.readU8(edRaw) || !r.readU8(srcRaw) ||
                !r.readU16(m.top250) || !r.readU8(flags)) {
                return false;
            }
            if (edRaw <= static_cast<std::uint8_t>(MediaEdition::Custom)) {
                m.edition = static_cast<MediaEdition>(edRaw);
            }
            if (srcRaw <= static_cast<std::uint8_t>(MediaSource::DiscStub)) {
                m.mediaSource = static_cast<MediaSource>(srcRaw);
            }
            m.lockData = (flags & 1U) != 0U;
            m.is3D = (flags & 2U) != 0U;
            m.isOffline = (flags & 4U) != 0U;
        }
        outSnap.movies.push_back(std::move(m));
    }

    // 3. TV Shows
    std::uint32_t showCount{0U};
    if (!r.readU32(showCount) || showCount > kMaxEntries) {
        return false;
    }
    outSnap.shows.reserve(showCount);
    for (std::uint32_t i{0U}; i < showCount; ++i) {
        TvShow s{};
        std::uint64_t sid{0U};
        std::uint64_t sSrc{0U};
        std::uint16_t yr{0U};
        std::uint32_t seaCount{0U};
        if (!r.readU64(sid) || !r.readU64(sSrc) || !r.readStr(s.title) || !r.readStr(s.status) ||
            !r.readU16(yr) || !r.readStrList(s.genres) || !r.readStrList(s.tags) ||
            !r.readRatings(s.ratings) || !r.readU32(seaCount) || seaCount > kMaxListItems) {
            return false;
        }
        s.id = MediaId{sid};
        s.sourceId = MediaId{sSrc};
        if (yr != 0U) {
            s.year = ReleaseYear::create(yr);
        }
        s.seasons.reserve(seaCount);
        for (std::uint32_t j{0U}; j < seaCount; ++j) {
            Season sea{};
            std::uint32_t epCount{0U};
            if (!r.readU16(sea.seasonNumber) || !r.readStr(sea.name) ||
                !r.readU32(epCount) || epCount > kMaxListItems) {
                return false;
            }
            sea.episodes.reserve(epCount);
            for (std::uint32_t k{0U}; k < epCount; ++k) {
                Episode ep{};
                std::uint8_t epW{0U};
                std::uint8_t hasR{0U};
                if (!r.readU16(ep.seasonNumber) || !r.readU16(ep.episodeNumber) ||
                    !r.readStr(ep.title) || !r.readU8(epW) || !r.readU8(hasR)) {
                    return false;
                }
                ep.watched = (epW != 0U);
                if (hasR != 0U) {
                    float val{0.0F};
                    if (!r.readFloat(val)) {
                        return false;
                    }
                    ep.rating = RatingScore::create(val);
                }
                sea.episodes.push_back(std::move(ep));
            }
            s.seasons.push_back(std::move(sea));
        }
        if (ver >= 3U) {
            std::uint8_t lockRaw{0U};
            if (!r.readStr(s.certification) || !r.readStrList(s.studios) ||
                !r.readStrList(s.countries) || !r.readStrList(s.spokenLanguages) ||
                !r.readStr(s.premiered) || !r.readStr(s.dateAdded) ||
                !r.readStr(s.trailerUrl) || !r.readStr(s.note) || !r.readU8(lockRaw)) {
                return false;
            }
            s.lockData = (lockRaw != 0U);
        }
        outSnap.shows.push_back(std::move(s));
    }

    // 4. Songs
    std::uint32_t songCount{0U};
    if (!r.readU32(songCount) || songCount > kMaxEntries) {
        return false;
    }
    outSnap.songs.reserve(songCount);
    for (std::uint32_t i{0U}; i < songCount; ++i) {
        Song sg{};
        std::uint64_t gid{0U};
        std::uint64_t gSrc{0U};
        std::uint16_t trk{0U};
        std::uint8_t hasR{0U};
        if (!r.readU64(gid) || !r.readU64(gSrc) || !r.readStr(sg.artistName) ||
            !r.readStr(sg.albumTitle) || !r.readStr(sg.title) || !r.readU16(trk) ||
            !r.readU32(sg.durationSec) || !r.readU32(sg.playCount) || !r.readU8(hasR)) {
            return false;
        }
        sg.id = MediaId{gid};
        sg.sourceId = MediaId{gSrc};
        if (trk != 0U) {
            sg.trackNumber = TrackNumber::create(trk);
        }
        if (hasR != 0U) {
            float val{0.0F};
            if (!r.readFloat(val)) {
                return false;
            }
            sg.rating = RatingScore::create(val);
        }
        if (!r.readStrList(sg.genres) || !r.readStrList(sg.tags) || !r.readMediaFile(sg.file)) {
            return false;
        }
        outSnap.songs.push_back(std::move(sg));
    }

    return r.remaining() == 0U;
}

tfm::file::FileError CatalogSnapshotCodec::save(tfm::file::IFileSystem& fs,
                                                std::string_view filePath,
                                                const SourceCatalogSnapshot& snap) {
    if (filePath.empty()) {
        return tfm::file::FileError::InvalidPath;
    }
    const std::size_t slash{filePath.find_last_of("/\\")};
    if (slash != std::string_view::npos && slash > 0U) {
        const tfm::file::FileError dirErr{fs.createDirs(filePath.substr(0U, slash))};
        if (dirErr != tfm::file::FileError::Ok) {
            return dirErr;
        }
    }
    std::vector<std::uint8_t> bytes{};
    if (!encode(snap, bytes)) {
        return tfm::file::FileError::IoError;
    }
    return fs.writeAtomic(filePath, bytes);
}

tfm::file::FileError CatalogSnapshotCodec::load(const tfm::file::IFileSystem& fs,
                                                std::string_view filePath,
                                                SourceCatalogSnapshot& outSnap) {
    if (filePath.empty()) {
        return tfm::file::FileError::InvalidPath;
    }
    std::vector<std::uint8_t> bytes{};
    const tfm::file::FileError readErr{fs.readBytes(filePath, bytes)};
    if (readErr != tfm::file::FileError::Ok) {
        return readErr;
    }
    return decode(bytes, outSnap) ? tfm::file::FileError::Ok : tfm::file::FileError::IoError;
}

void CatalogSnapshotCodec::mergeMovies(const std::vector<Movie>& prior,
                                       std::vector<Movie>& scanned) {
    if (prior.empty() || scanned.empty()) {
        return;
    }
    std::map<std::string, const Movie*, std::less<>> priorByKey{};
    for (const Movie& pm : prior) {
        const std::string key{primaryVideoKey(pm)};
        if (!key.empty()) {
            priorByKey[key] = &pm;
        }
    }

    for (Movie& sm : scanned) {
        const std::string key{primaryVideoKey(sm)};
        const auto it{priorByKey.find(key)};
        if (it == priorByKey.end()) {
            continue;
        }
        const Movie& old{*it->second};
        if (old.watched && !sm.watched) {
            sm.watched = true;
            if (sm.playCount < old.playCount) {
                sm.playCount = old.playCount;
            }
        }
        if (sm.tags.empty() && !old.tags.empty()) {
            sm.tags = old.tags;
        }
        if (sm.genres.empty() && !old.genres.empty()) {
            sm.genres = old.genres;
        }
        if (sm.ratings.empty() && !old.ratings.empty()) {
            sm.ratings = old.ratings;
        }
    }
}

void CatalogSnapshotCodec::mergeShows(const std::vector<TvShow>& prior,
                                      std::vector<TvShow>& scanned) {
    if (prior.empty() || scanned.empty()) {
        return;
    }
    std::map<std::string, const TvShow*, std::less<>> priorByTitle{};
    for (const TvShow& ps : prior) {
        if (!ps.title.empty()) {
            priorByTitle[ps.title] = &ps;
        }
    }
    for (TvShow& ss : scanned) {
        const auto it{priorByTitle.find(ss.title)};
        if (it == priorByTitle.end()) {
            continue;
        }
        const TvShow& old{*it->second};
        if (ss.tags.empty() && !old.tags.empty()) {
            ss.tags = old.tags;
        }
        if (ss.genres.empty() && !old.genres.empty()) {
            ss.genres = old.genres;
        }
        if (ss.ratings.empty() && !old.ratings.empty()) {
            ss.ratings = old.ratings;
        }
        std::map<std::uint32_t, const Episode*> priorEps{};
        for (const Season& pSea : old.seasons) {
            for (const Episode& pEp : pSea.episodes) {
                const std::uint32_t epKey{
                    (static_cast<std::uint32_t>(pEp.seasonNumber) << 16U) |
                    static_cast<std::uint32_t>(pEp.episodeNumber)};
                priorEps[epKey] = &pEp;
            }
        }
        for (Season& sSea : ss.seasons) {
            for (Episode& sEp : sSea.episodes) {
                const std::uint32_t epKey{
                    (static_cast<std::uint32_t>(sEp.seasonNumber) << 16U) |
                    static_cast<std::uint32_t>(sEp.episodeNumber)};
                const auto epIt{priorEps.find(epKey)};
                if (epIt == priorEps.end()) {
                    continue;
                }
                if (epIt->second->watched && !sEp.watched) {
                    sEp.watched = true;
                }
                if (!sEp.rating.has_value() && epIt->second->rating.has_value()) {
                    sEp.rating = epIt->second->rating;
                }
            }
        }
    }
}

void CatalogSnapshotCodec::mergeSongs(const std::vector<Song>& prior,
                                      std::vector<Song>& scanned) {
    if (prior.empty() || scanned.empty()) {
        return;
    }
    auto songKey = [](const Song& s) -> std::string {
        if (!s.file.relativePath.empty()) {
            return s.file.relativePath;
        }
        return s.artistName + "|" + s.albumTitle + "|" + s.title;
    };
    std::map<std::string, const Song*, std::less<>> priorByKey{};
    for (const Song& ps : prior) {
        const std::string key{songKey(ps)};
        if (!key.empty()) {
            priorByKey[key] = &ps;
        }
    }
    for (Song& ss : scanned) {
        const auto it{priorByKey.find(songKey(ss))};
        if (it == priorByKey.end()) {
            continue;
        }
        const Song& old{*it->second};
        if (ss.playCount < old.playCount) {
            ss.playCount = old.playCount;
        }
        if (ss.tags.empty() && !old.tags.empty()) {
            ss.tags = old.tags;
        }
        if (ss.genres.empty() && !old.genres.empty()) {
            ss.genres = old.genres;
        }
        if (!ss.rating.has_value() && old.rating.has_value()) {
            ss.rating = old.rating;
        }
    }
}

} // namespace tfm::media
