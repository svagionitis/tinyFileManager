/// @file TestAudioTagReader.cpp
/// @brief Unit and edge-case tests for ID3v1/v2, FLAC Vorbis, and Ogg/Opus AudioTagReader.
#include <cstddef>
#include <cstdint>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "AudioTagReader.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "MediaLibraryIndexer.h"
#include "MediaScanSettings.h"
#include "MockFileSystem.h"

namespace {

void appendBe32(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>((v >> 24U) & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((v >> 16U) & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFU));
}

void appendBe24(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>((v >> 16U) & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFU));
}

void appendLe32(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((v >> 16U) & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((v >> 24U) & 0xFFU));
}

void appendSynchsafe(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>((v >> 21U) & 0x7FU));
    buf.push_back(static_cast<std::uint8_t>((v >> 14U) & 0x7FU));
    buf.push_back(static_cast<std::uint8_t>((v >> 7U) & 0x7FU));
    buf.push_back(static_cast<std::uint8_t>(v & 0x7FU));
}

void appendStr(std::vector<std::uint8_t>& buf, const std::string& s) {
    for (const char ch : s) {
        buf.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
}

void appendId3v23Text(std::vector<std::uint8_t>& frames, const std::string& id,
                      std::uint8_t enc, const std::vector<std::uint8_t>& body) {
    appendStr(frames, id);
    appendBe32(frames, static_cast<std::uint32_t>(body.size() + 1U));
    frames.push_back(0U);
    frames.push_back(0U);
    frames.push_back(enc);
    frames.insert(frames.end(), body.begin(), body.end());
}

void appendId3v24Text(std::vector<std::uint8_t>& frames, const std::string& id,
                      const std::string& text) {
    appendStr(frames, id);
    appendSynchsafe(frames, static_cast<std::uint32_t>(text.size() + 1U));
    frames.push_back(0U);
    frames.push_back(0U);
    frames.push_back(3U); // UTF-8
    appendStr(frames, text);
}

TEST(AudioTagReaderTests, ParsesId3v23Utf16BomAndPairNumbers) {
    std::vector<std::uint8_t> frames{};
    // TIT2 encoded as UTF-16LE with BOM: "Hi"
    appendId3v23Text(frames, "TIT2", 1U, {0xFFU, 0xFEU, 'H', 0U, 'i', 0U});
    appendId3v23Text(frames, "TPE1", 0U, {'P', 'i', 'n', 'k'});
    appendId3v23Text(frames, "TYER", 0U, {'1', '9', '7', '3'});
    appendId3v23Text(frames, "TRCK", 0U, {'3', '/', '1', '2'});
    appendId3v23Text(frames, "TPOS", 0U, {'1', '/', '2'});

    std::vector<std::uint8_t> buf{'I', 'D', '3', 3U, 0U, 0U};
    appendSynchsafe(buf, static_cast<std::uint32_t>(frames.size()));
    buf.insert(buf.end(), frames.begin(), frames.end());

    tfm::media::AudioTags tags{};
    ASSERT_TRUE(tfm::media::AudioTagReader::parseBytes(buf.data(), buf.size(), tags));
    EXPECT_EQ(tags.title, "Hi");
    EXPECT_EQ(tags.artist, "Pink");
    EXPECT_EQ(tags.year, 1973U);
    EXPECT_EQ(tags.trackNumber, 3U);
    EXPECT_EQ(tags.trackTotal, 12U);
    EXPECT_EQ(tags.discNumber, 1U);
    EXPECT_EQ(tags.discTotal, 2U);
}

TEST(AudioTagReaderTests, ParsesId3v24TdrcAndId3v11Fallback) {
    std::vector<std::uint8_t> frames{};
    appendId3v24Text(frames, "TIT2", "Time");
    appendId3v24Text(frames, "TDRC", "2021-05-14");
    appendId3v24Text(frames, "TALB", "Dark Side");
    std::vector<std::uint8_t> buf{'I', 'D', '3', 4U, 0U, 0U};
    appendSynchsafe(buf, static_cast<std::uint32_t>(frames.size()));
    buf.insert(buf.end(), frames.begin(), frames.end());

    tfm::media::AudioTags tags{};
    ASSERT_TRUE(tfm::media::AudioTagReader::parseBytes(buf.data(), buf.size(), tags));
    EXPECT_EQ(tags.title, "Time");
    EXPECT_EQ(tags.album, "Dark Side");
    EXPECT_EQ(tags.year, 2021U);

    // ID3v1.1 128-byte tail block.
    std::vector<std::uint8_t> v1(128U, 0U);
    v1[0U] = 'T';
    v1[1U] = 'A';
    v1[2U] = 'G';
    const std::string t{"SongTitle"};
    for (std::size_t i{0U}; i < t.size(); ++i) {
        v1[3U + i] = static_cast<std::uint8_t>(t[i]);
    }
    const std::string yr{"1999"};
    for (std::size_t i{0U}; i < yr.size(); ++i) {
        v1[93U + i] = static_cast<std::uint8_t>(yr[i]);
    }
    v1[125U] = 0U;
    v1[126U] = 7U;

    tfm::media::AudioTags v1Tags{};
    ASSERT_TRUE(tfm::media::AudioTagReader::parseId3v1(v1.data(), v1.size(), v1Tags));
    EXPECT_EQ(v1Tags.title, "SongTitle");
    EXPECT_EQ(v1Tags.year, 1999U);
    EXPECT_EQ(v1Tags.trackNumber, 7U);
}

TEST(AudioTagReaderTests, ParsesFlacVorbisOpusTagsAndRejectsMalformedBuffers) {
    auto buildVorbis = []() {
        std::vector<std::uint8_t> vb{};
        const std::string vendor{"tfm"};
        appendLe32(vb, static_cast<std::uint32_t>(vendor.size()));
        appendStr(vb, vendor);
        const std::vector<std::string> entries{
            "title=Echoes", "ARTIST=Pink Floyd", "ALBUM=Meddle",
            "DATE=1971", "TRACKNUMBER=6/6", "DISCNUMBER=1", "LYRICS=Overhead"
        };
        appendLe32(vb, static_cast<std::uint32_t>(entries.size()));
        for (const std::string& e : entries) {
            appendLe32(vb, static_cast<std::uint32_t>(e.size()));
            appendStr(vb, e);
        }
        return vb;
    };

    const std::vector<std::uint8_t> vb{buildVorbis()};
    std::vector<std::uint8_t> flac{'f', 'L', 'a', 'C', 0x84U};
    appendBe24(flac, static_cast<std::uint32_t>(vb.size()));
    flac.insert(flac.end(), vb.begin(), vb.end());

    tfm::media::AudioTags fTags{};
    ASSERT_TRUE(tfm::media::AudioTagReader::parseBytes(flac.data(), flac.size(), fTags));
    EXPECT_EQ(fTags.title, "Echoes");
    EXPECT_EQ(fTags.artist, "Pink Floyd");
    EXPECT_EQ(fTags.album, "Meddle");
    EXPECT_EQ(fTags.year, 1971U);
    EXPECT_EQ(fTags.trackNumber, 6U);
    EXPECT_EQ(fTags.trackTotal, 6U);
    EXPECT_EQ(fTags.discNumber, 1U);
    EXPECT_EQ(fTags.lyrics, "Overhead");

    // Ogg OpusTags via readTags() on MockFileSystem.
    std::vector<std::uint8_t> opus(28U, 0U);
    opus[0U] = 'O';
    opus[1U] = 'g';
    opus[2U] = 'g';
    opus[3U] = 'S';
    appendStr(opus, "OpusTags");
    opus.insert(opus.end(), vb.begin(), vb.end());

    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/music"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/music/track.opus", opus), tfm::file::FileError::Ok);
    tfm::media::AudioTags oTags{};
    ASSERT_TRUE(tfm::media::AudioTagReader::readTags(fs, "/music/track.opus", oTags));
    EXPECT_EQ(oTags.title, "Echoes");

    // Malformed: null, empty, truncated, invalid synchsafe bit.
    tfm::media::AudioTags bad{};
    EXPECT_FALSE(tfm::media::AudioTagReader::parseBytes(nullptr, 0U, bad));
    const std::vector<std::uint8_t> badSync{'I', 'D', '3', 3U, 0U, 0U, 0x80U, 0U, 0U, 10U};
    EXPECT_FALSE(tfm::media::AudioTagReader::parseBytes(badSync.data(), badSync.size(), bad));
}

TEST(AudioTagReaderTests, IndexMusicEnrichesEmptySongFieldsFromEmbeddedTags) {
    std::vector<std::uint8_t> vb{};
    const std::string vendor{"tfm"};
    appendLe32(vb, static_cast<std::uint32_t>(vendor.size()));
    appendStr(vb, vendor);
    const std::vector<std::string> entries{
        "GENRE=Progressive Rock", "DATE=1973", "TRACKNUMBER=4", "DISCNUMBER=2", "LYRICS=Ticking"
    };
    appendLe32(vb, static_cast<std::uint32_t>(entries.size()));
    for (const std::string& e : entries) {
        appendLe32(vb, static_cast<std::uint32_t>(e.size()));
        appendStr(vb, e);
    }
    std::vector<std::uint8_t> flac{'f', 'L', 'a', 'C', 0x84U};
    appendBe24(flac, static_cast<std::uint32_t>(vb.size()));
    flac.insert(flac.end(), vb.begin(), vb.end());

    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/music/Pink Floyd/Dark Side"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/music/Pink Floyd/Dark Side/Time.flac", flac),
              tfm::file::FileError::Ok);

    std::vector<tfm::file::ScannedEntry> scanned{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/music", {}, {}, scanned), tfm::file::FileError::Ok);
    tfm::media::MediaScanSettings mSettings{};
    mSettings.probeMediaOnScan = true;

    const tfm::media::MusicIndexResult res{
        tfm::media::MediaLibraryIndexer::indexMusic(
            fs, tfm::media::MediaId{1U}, "/music", scanned, mSettings)};
    ASSERT_EQ(res.songs.size(), 1U);
    const tfm::media::Song& s{res.songs[0U]};
    ASSERT_EQ(s.genres.size(), 1U);
    EXPECT_EQ(s.genres[0U], "Progressive Rock");
    ASSERT_TRUE(s.year.has_value());
    EXPECT_EQ(s.year->value(), 1973U);
    ASSERT_TRUE(s.trackNumber.has_value());
    EXPECT_EQ(s.trackNumber->value(), 4U);
    ASSERT_TRUE(s.discNumber.has_value());
    EXPECT_EQ(s.discNumber->value(), 2U);
    EXPECT_EQ(s.lyrics, "Ticking");
}

} // namespace
