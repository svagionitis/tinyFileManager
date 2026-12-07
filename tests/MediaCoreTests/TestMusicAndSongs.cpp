/// @file TestMusicAndSongs.cpp
/// @brief Unit, NFO, audio probe, and catalog tests for MediaCore Music & Songs support.

#include <cstdint>

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "BuiltinMediaProbe.h"
#include "ICatalogStore.h"
#include "IMediaProbe.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MemoryCatalogStore.h"
#include "NfoCodec.h"
#include "XmlLite.h"

namespace {

TEST(MusicAndSongsTests, ValidatesTrackDiscAndMusicProviderSlugs) {
    EXPECT_FALSE(tfm::media::TrackNumber::create(0U).has_value());
    EXPECT_TRUE(tfm::media::TrackNumber::create(1U).has_value());
    EXPECT_TRUE(tfm::media::TrackNumber::create(9999U).has_value());
    EXPECT_FALSE(tfm::media::TrackNumber::create(10000U).has_value());

    EXPECT_FALSE(tfm::media::DiscNumber::create(0U).has_value());
    EXPECT_TRUE(tfm::media::DiscNumber::create(1U).has_value());
    EXPECT_TRUE(tfm::media::DiscNumber::create(999U).has_value());
    EXPECT_FALSE(tfm::media::DiscNumber::create(1000U).has_value());

    EXPECT_EQ(tfm::media::parseProvider("MusicBrainz"), tfm::media::ExternalProvider::MusicBrainz);
    EXPECT_EQ(tfm::media::parseProvider("discogs"), tfm::media::ExternalProvider::Discogs);
    EXPECT_EQ(tfm::media::providerSlug(tfm::media::ExternalProvider::MusicBrainz), "musicbrainz");
}

TEST(MusicAndSongsTests, ArtistAndAlbumNfoRoundTrip) {
    tfm::media::Artist artist{};
    artist.name = "Daft Punk";
    artist.sortName = "Daft Punk";
    artist.biography = "French electronic music duo.";
    artist.genres = {"Electronic", "House"};
    artist.externalIds.push_back({"056e4f3e-d505-4dad-8ec1-d04f521cbb56",
                                  tfm::media::ExternalProvider::MusicBrainz, true});

    const std::string artistXml{tfm::media::NfoCodec::writeArtistNfo(artist)};
    tfm::media::Artist parsedArtist{};
    ASSERT_EQ(tfm::media::NfoCodec::parseArtistNfo(artistXml, parsedArtist), tfm::media::XmlError::Ok);
    EXPECT_EQ(parsedArtist.name, "Daft Punk");
    EXPECT_EQ(parsedArtist.genres.size(), 2U);
    ASSERT_EQ(parsedArtist.externalIds.size(), 1U);
    EXPECT_EQ(parsedArtist.externalIds[0].provider, tfm::media::ExternalProvider::MusicBrainz);

    tfm::media::Album album{};
    album.title = "Discovery";
    album.artistName = "Daft Punk";
    album.year = tfm::media::ReleaseYear::create(2001U);
    album.genres = {"Electronic"};
    tfm::media::Song s1{};
    s1.title = "One More Time";
    s1.trackNumber = tfm::media::TrackNumber::create(1U);
    s1.durationSec = 320U;
    album.songs.push_back(s1);

    const std::string albumXml{tfm::media::NfoCodec::writeAlbumNfo(album)};
    tfm::media::Album parsedAlbum{};
    ASSERT_EQ(tfm::media::NfoCodec::parseAlbumNfo(albumXml, parsedAlbum), tfm::media::XmlError::Ok);
    EXPECT_EQ(parsedAlbum.title, "Discovery");
    ASSERT_TRUE(parsedAlbum.year.has_value());
    EXPECT_EQ(parsedAlbum.year->value(), 2001U);
    ASSERT_EQ(parsedAlbum.songs.size(), 1U);
    EXPECT_EQ(parsedAlbum.songs[0].title, "One More Time");
    ASSERT_TRUE(parsedAlbum.songs[0].trackNumber.has_value());
    EXPECT_EQ(parsedAlbum.songs[0].trackNumber->value(), 1U);
    EXPECT_EQ(parsedAlbum.songs[0].durationSec, 320U);
}

TEST(MusicAndSongsTests, ProbesFlacStreaminfoAndMp3Id3v2Headers) {
    // Valid 42-byte FLAC header: 44100 Hz, 2 channels, 16-bit, 441000 samples (10,000 ms).
    std::vector<std::uint8_t> flac(42U, 0U);
    flac[0] = 'f';
    flac[1] = 'L';
    flac[2] = 'a';
    flac[3] = 'C';
    flac[4] = 0x80U; // last-metadata-block=1, type=0 (STREAMINFO)
    flac[7] = 34U;   // block length = 34
    // Sample rate 44100 = 0x0AC44 -> bits [19:12]=0x0A, [11:4]=0xC4, [3:0]=0x4
    // Channels 2 -> (2-1)=1 -> bits [3:1]=001 -> byte 12 = (0x4 << 4) | (1 << 1) = 0x42
    flac[18] = 0x0AU;
    flac[19] = 0xC4U;
    flac[20] = 0x42U;
    // totalSamples = 441000 = 0x0006BAA8
    flac[22] = 0x00U;
    flac[23] = 0x06U;
    flac[24] = 0xBAU;
    flac[25] = 0xA8U;

    tfm::media::TechInfo info{};
    ASSERT_EQ(tfm::media::BuiltinMediaProbe::probeBytes(flac.data(), flac.size(), info),
              tfm::media::ProbeError::Ok);
    EXPECT_EQ(info.container, "flac");
    EXPECT_EQ(info.audioCodec, "flac");
    EXPECT_EQ(info.sampleRateHz, 44100U);
    EXPECT_EQ(info.audioChannels, 2U);
    EXPECT_EQ(info.durationMs, 10000U);

    // Valid ID3v2 (size 0) + MPEG1 Layer III frame: 320 kbps (0xE), 44100 Hz (0x0), stereo (0x0).
    const std::vector<std::uint8_t> mp3{
        'I', 'D', '3', 0x03U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U,
        0xFFU, 0xFBU, 0xE0U, 0x00U
    };
    ASSERT_EQ(tfm::media::BuiltinMediaProbe::probeBytes(mp3.data(), mp3.size(), info),
              tfm::media::ProbeError::Ok);
    EXPECT_EQ(info.container, "mp3");
    EXPECT_EQ(info.bitrateKbps, 320U);
    EXPECT_EQ(info.sampleRateHz, 44100U);
    EXPECT_EQ(info.audioChannels, 2U);

    // Malformed ID3v2 with invalid non-synchsafe size byte (MSB = 1).
    const std::vector<std::uint8_t> badMp3{
        'I', 'D', '3', 0x03U, 0x00U, 0x00U, 0x80U, 0x00U, 0x00U, 0x00U
    };
    EXPECT_EQ(tfm::media::BuiltinMediaProbe::probeBytes(badMp3.data(), badMp3.size(), info),
              tfm::media::ProbeError::MalformedContainer);
}

TEST(MusicAndSongsTests, CatalogStoreManagesArtistsAlbumsAndOrderedSongs) {
    tfm::media::MemoryCatalogStore store{};
    EXPECT_GE(store.schemaVersion(), 2U);

    tfm::media::Artist artist{};
    artist.name = "Daft Punk";
    ASSERT_EQ(store.upsertArtist(artist), tfm::media::CatalogError::Ok);

    tfm::media::Album album{};
    album.artistId = artist.id;
    album.title = "Discovery";
    album.artistName = "Daft Punk";
    ASSERT_EQ(store.upsertAlbum(album), tfm::media::CatalogError::Ok);

    tfm::media::Song track2{};
    track2.artistId = artist.id;
    track2.albumId = album.id;
    track2.title = "Aerodynamic";
    track2.artistName = "Daft Punk";
    track2.albumTitle = "Discovery";
    track2.discNumber = tfm::media::DiscNumber::create(1U);
    track2.trackNumber = tfm::media::TrackNumber::create(2U);
    ASSERT_EQ(store.upsertSong(track2), tfm::media::CatalogError::Ok);

    tfm::media::Song track1{};
    track1.artistId = artist.id;
    track1.albumId = album.id;
    track1.title = "One More Time";
    track1.artistName = "Daft Punk";
    track1.albumTitle = "Discovery";
    track1.discNumber = tfm::media::DiscNumber::create(1U);
    track1.trackNumber = tfm::media::TrackNumber::create(1U);
    ASSERT_EQ(store.upsertSong(track1), tfm::media::CatalogError::Ok);

    std::vector<tfm::media::Song> ordered{};
    ASSERT_EQ(store.listAlbumSongs(album.id, ordered), tfm::media::CatalogError::Ok);
    ASSERT_EQ(ordered.size(), 2U);
    EXPECT_EQ(ordered[0].title, "One More Time");
    EXPECT_EQ(ordered[1].title, "Aerodynamic");

    std::vector<tfm::media::Song> hits{};
    ASSERT_EQ(store.searchSongs("aero", hits), tfm::media::CatalogError::Ok);
    ASSERT_EQ(hits.size(), 1U);
    EXPECT_EQ(hits[0].title, "Aerodynamic");

    ASSERT_EQ(store.removeSong(track1.id), tfm::media::CatalogError::Ok);
    tfm::media::Song fetched{};
    EXPECT_EQ(store.findSong(track1.id, fetched), tfm::media::CatalogError::NotFound);
}

} // namespace
