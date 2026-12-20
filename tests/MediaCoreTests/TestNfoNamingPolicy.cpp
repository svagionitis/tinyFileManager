/// @file TestNfoNamingPolicy.cpp
/// @brief Edge-case, MC/DC, zero-heap, and integration tests for NfoNamingPolicy.

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "BatchMediaRunner.h"
#include "CancelToken.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "MediaEntities.h"
#include "MediaLibraryIndexer.h"
#include "MediaScanSettings.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"
#include "ModuleConfigs.h"
#include "NfoCodec.h"
#include "NfoNamingPolicy.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::media::BatchMediaRunner;
using tfm::media::BatchRunResult;
using tfm::media::DiscLayoutKind;
using tfm::media::DiscNfoPlacement;
using tfm::media::MediaFile;
using tfm::media::MediaLibraryIndexer;
using tfm::media::MediaScanSettings;
using tfm::media::Movie;
using tfm::media::MovieNfoFilename;
using tfm::media::MoviesConfig;
using tfm::media::NfoCodec;
using tfm::media::NfoNamingPolicy;
using tfm::media::NfoWriteOpts;

[[nodiscard]] std::vector<std::uint8_t> toBytes(std::string_view s) {
    std::vector<std::uint8_t> out{};
    out.reserve(s.size());
    for (const char ch : s) {
        out.push_back(static_cast<std::uint8_t>(static_cast<unsigned char>(ch)));
    }
    return out;
}

[[nodiscard]] Movie makeMovieWithPath(std::string title, std::string relPath) {
    Movie m{};
    m.title = std::move(title);
    MediaFile mf{};
    mf.relativePath = std::move(relPath);
    mf.kind = tfm::file::MediaFileKind::Video;
    m.files.push_back(std::move(mf));
    return m;
}

TEST(NfoNamingPolicyTest, DetectDiscLayoutAndSlugsAreZeroHeapNoexcept) {
    static_assert(noexcept(NfoNamingPolicy::detectDiscLayout("a/VIDEO_TS/VTS_01_1.VOB")),
                  "detectDiscLayout must be noexcept");
    static_assert(noexcept(NfoNamingPolicy::stripStackingSuffix("Movie CD1")),
                  "stripStackingSuffix must be noexcept");

    tfm::test::ZeroHeapGuard guard{};
    EXPECT_EQ(NfoNamingPolicy::detectDiscLayout("Dune/VIDEO_TS/VTS_01_1.VOB"),
              DiscLayoutKind::DvdVideoTs);
    EXPECT_EQ(NfoNamingPolicy::detectDiscLayout("Dune\\video_ts\\VIDEO_TS.IFO"),
              DiscLayoutKind::DvdVideoTs);
    EXPECT_EQ(NfoNamingPolicy::detectDiscLayout("Avatar/BDMV/STREAM/00000.m2ts"),
              DiscLayoutKind::BluRayBdmv);
    EXPECT_EQ(NfoNamingPolicy::detectDiscLayout("Avatar/bdmv/index.bdmv"),
              DiscLayoutKind::BluRayBdmv);
    EXPECT_EQ(NfoNamingPolicy::detectDiscLayout("Matrix/Matrix.ISO"),
              DiscLayoutKind::IsoImage);
    EXPECT_EQ(NfoNamingPolicy::detectDiscLayout("Matrix/Matrix.img"),
              DiscLayoutKind::IsoImage);
    EXPECT_EQ(NfoNamingPolicy::detectDiscLayout("Dune (2021)/Dune (2021).mkv"),
              DiscLayoutKind::None);

    MovieNfoFilename fn{MovieNfoFilename::FilenameNfo};
    EXPECT_TRUE(NfoNamingPolicy::parseFilenameSlug("movie.nfo", fn));
    EXPECT_EQ(fn, MovieNfoFilename::MovieNfo);
    EXPECT_TRUE(NfoNamingPolicy::parseFilenameSlug("VIDEO_TS.nfo", fn));
    EXPECT_EQ(fn, MovieNfoFilename::DiscFolderNfo);
    EXPECT_TRUE(NfoNamingPolicy::parseFilenameSlug("<folder>.nfo", fn));
    EXPECT_EQ(fn, MovieNfoFilename::DirectoryNfo);
    EXPECT_FALSE(NfoNamingPolicy::parseFilenameSlug("unknown", fn));

    DiscNfoPlacement pl{DiscNfoPlacement::DiscSubfolder};
    EXPECT_TRUE(NfoNamingPolicy::parsePlacement("movie-root", pl));
    EXPECT_EQ(pl, DiscNfoPlacement::MovieRoot);
    EXPECT_TRUE(NfoNamingPolicy::parsePlacement("disc-subfolder", pl));
    EXPECT_EQ(pl, DiscNfoPlacement::DiscSubfolder);
    EXPECT_FALSE(NfoNamingPolicy::parsePlacement("invalid", pl));

    EXPECT_EQ(NfoNamingPolicy::stripStackingSuffix("Dune (2021) CD1"), "Dune (2021)");
    EXPECT_EQ(NfoNamingPolicy::stripStackingSuffix("Dune.Part.2"), "Dune");
    EXPECT_EQ(NfoNamingPolicy::stripStackingSuffix("Dune_Disc_1"), "Dune");
    EXPECT_EQ(NfoNamingPolicy::stripStackingSuffix("2001"), "2001");
    EXPECT_EQ(guard.allocCount(), 0U);
}

TEST(NfoNamingPolicyTest, ResolveRegularStackedIsoAndDiscLayouts) {
    // 1. Stacked movie strips CD1 for <stem>.nfo and supports multi-filename write.
    {
        const Movie m{makeMovieWithPath("Heat", "Heat (1995)/Heat (1995) CD1.mkv")};
        NfoNamingPolicy pol{};
        pol.movieFilenames = {MovieNfoFilename::FilenameNfo,
                              MovieNfoFilename::MovieNfo,
                              MovieNfoFilename::DirectoryNfo};
        const std::vector<std::string> paths{NfoNamingPolicy::resolveMoviePaths(m, pol, false)};
        // <stem>.nfo and <folder>.nfo both resolve to Heat (1995)/Heat (1995).nfo -> deduplicated!
        ASSERT_EQ(paths.size(), 2U);
        EXPECT_EQ(paths[0U], "Heat (1995)/Heat (1995).nfo");
        EXPECT_EQ(paths[1U], "Heat (1995)/movie.nfo");
    }

    // 2. DVD VIDEO_TS: DiscSubfolder vs MovieRoot.
    {
        const Movie dvd{makeMovieWithPath("Alien", "Alien (1979)/VIDEO_TS/VTS_01_1.VOB")};
        NfoNamingPolicy subPol{};
        subPol.movieFilenames = {MovieNfoFilename::DiscFolderNfo, MovieNfoFilename::MovieNfo};
        subPol.discPlacement = DiscNfoPlacement::DiscSubfolder;
        const std::vector<std::string> subPaths{NfoNamingPolicy::resolveMoviePaths(dvd, subPol, false)};
        ASSERT_EQ(subPaths.size(), 2U);
        EXPECT_EQ(subPaths[0U], "Alien (1979)/VIDEO_TS/VIDEO_TS.nfo");
        EXPECT_EQ(subPaths[1U], "Alien (1979)/movie.nfo");

        NfoNamingPolicy rootPol{subPol};
        rootPol.discPlacement = DiscNfoPlacement::MovieRoot;
        const std::vector<std::string> rootPaths{NfoNamingPolicy::resolveMoviePaths(dvd, rootPol, false)};
        ASSERT_EQ(rootPaths.size(), 2U);
        EXPECT_EQ(rootPaths[0U], "Alien (1979)/VIDEO_TS.nfo");
        EXPECT_EQ(rootPaths[1U], "Alien (1979)/movie.nfo");
    }

    // 3. Blu-ray BDMV: DiscSubfolder vs MovieRoot.
    {
        const Movie bd{makeMovieWithPath("Avatar", "Avatar (2009)/BDMV/STREAM/00000.m2ts")};
        NfoNamingPolicy subPol{};
        subPol.movieFilenames = {MovieNfoFilename::FilenameNfo};
        subPol.discPlacement = DiscNfoPlacement::DiscSubfolder;
        const std::vector<std::string> subPaths{NfoNamingPolicy::resolveMoviePaths(bd, subPol, false)};
        ASSERT_EQ(subPaths.size(), 1U);
        EXPECT_EQ(subPaths[0U], "Avatar (2009)/BDMV/index.nfo");

        subPol.discPlacement = DiscNfoPlacement::MovieRoot;
        const std::vector<std::string> rootPaths{NfoNamingPolicy::resolveMoviePaths(bd, subPol, false)};
        ASSERT_EQ(rootPaths.size(), 1U);
        EXPECT_EQ(rootPaths[0U], "Avatar (2009)/index.nfo");
    }

    // 4. ISO image and offline .disc stub.
    {
        const Movie iso{makeMovieWithPath("Matrix", "Matrix (1999)/Matrix.iso")};
        const std::vector<std::string> isoPaths{
            NfoNamingPolicy::resolveMoviePaths(iso, NfoNamingPolicy{}, false)};
        ASSERT_EQ(isoPaths.size(), 1U);
        EXPECT_EQ(isoPaths[0U], "Matrix (1999)/Matrix.nfo");

        const Movie stub{makeMovieWithPath("Jaws", "Jaws (1975)/Jaws (1975).bluray.disc")};
        const std::vector<std::string> stubPaths{
            NfoNamingPolicy::resolveMoviePaths(stub, NfoNamingPolicy{}, false)};
        ASSERT_EQ(stubPaths.size(), 1U);
        EXPECT_EQ(stubPaths[0U], "Jaws (1975)/Jaws (1975).bluray.nfo");
    }
}

TEST(NfoNamingPolicyTest, MultiMovieGuardMcdcAndTraversalRejection) {
    const Movie m{makeMovieWithPath("Inception", "FlatMovies/Inception (2010).mkv")};
    NfoNamingPolicy pol{};
    pol.movieFilenames = {MovieNfoFilename::MovieNfo, MovieNfoFilename::DirectoryNfo};

    // MC/DC (T, T): multi-movie dir + guard ON -> drops generic names, falls back to <stem>.nfo.
    pol.skipGenericForMultiMovieDir = true;
    const std::vector<std::string> safePaths{NfoNamingPolicy::resolveMoviePaths(m, pol, true)};
    ASSERT_EQ(safePaths.size(), 1U);
    EXPECT_EQ(safePaths[0U], "FlatMovies/Inception (2010).nfo");

    // MC/DC (T, F): multi-movie dir + guard OFF -> keeps movie.nfo and FlatMovies.nfo.
    pol.skipGenericForMultiMovieDir = false;
    const std::vector<std::string> unsafePaths{NfoNamingPolicy::resolveMoviePaths(m, pol, true)};
    ASSERT_EQ(unsafePaths.size(), 2U);
    EXPECT_EQ(unsafePaths[0U], "FlatMovies/movie.nfo");
    EXPECT_EQ(unsafePaths[1U], "FlatMovies/FlatMovies.nfo");

    // MC/DC (F, T): single-movie dir + guard ON -> keeps movie.nfo and FlatMovies.nfo.
    pol.skipGenericForMultiMovieDir = true;
    const std::vector<std::string> singlePaths{NfoNamingPolicy::resolveMoviePaths(m, pol, false)};
    ASSERT_EQ(singlePaths.size(), 2U);
    EXPECT_EQ(singlePaths[0U], "FlatMovies/movie.nfo");

    // Traversal and empty files are rejected cleanly.
    const Movie evil{makeMovieWithPath("Evil", "../escape/evil.mkv")};
    EXPECT_TRUE(NfoNamingPolicy::resolveMoviePaths(evil, pol, false).empty());
    const Movie empty{};
    EXPECT_TRUE(NfoNamingPolicy::resolveMoviePaths(empty, pol, false).empty());
}

TEST(NfoNamingPolicyTest, IndexerDiscoversAndParsesDiscFolderNfos) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/lib/Alien (1979)/VIDEO_TS"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/lib/Avatar (2009)/BDMV/STREAM"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/Alien (1979)/VIDEO_TS/VTS_01_1.VOB", toBytes("vob")),
              tfm::file::FileError::Ok);
    ASSERT_EQ(fs.writeAtomic("/lib/Avatar (2009)/BDMV/STREAM/00000.m2ts", toBytes("m2ts")),
              tfm::file::FileError::Ok);

    Movie alienMeta{};
    alienMeta.title = "Alien Director Cut";
    alienMeta.year = tfm::media::ReleaseYear::create(1979U);
    ASSERT_EQ(fs.writeAtomic("/lib/Alien (1979)/VIDEO_TS/VIDEO_TS.nfo",
                             toBytes(NfoCodec::writeMovieNfo(alienMeta))),
              tfm::file::FileError::Ok);

    Movie avatarMeta{};
    avatarMeta.title = "Avatar Extended";
    avatarMeta.year = tfm::media::ReleaseYear::create(2009U);
    ASSERT_EQ(fs.writeAtomic("/lib/Avatar (2009)/BDMV/index.nfo",
                             toBytes(NfoCodec::writeMovieNfo(avatarMeta))),
              tfm::file::FileError::Ok);

    std::vector<tfm::file::ScannedEntry> entries{};
    tfm::file::CancelToken cancel{};
    ASSERT_EQ(tfm::file::FileScanner::scan(fs, "/lib", {}, cancel, entries),
              tfm::file::FileError::Ok);

    MediaScanSettings cfg{};
    cfg.detectDiscFolders = true;
    cfg.parseNfoOnScan = true;
    cfg.probeMediaOnScan = false;
    const std::vector<Movie> movies{MediaLibraryIndexer::indexMovies(
        fs, tfm::media::MediaId{1U}, "/lib", entries, cfg)};

    ASSERT_EQ(movies.size(), 2U);
    EXPECT_EQ(movies[0U].title, "Alien Director Cut");
    EXPECT_EQ(movies[1U].title, "Avatar Extended");
}

TEST(NfoNamingPolicyTest, BatchRunnerWritesMultiFilenameDiscAndProtectsFlatDir) {
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/m/Dune (2021)"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/m/Alien (1979)/VIDEO_TS"), tfm::file::FileError::Ok);
    ASSERT_EQ(fs.createDirs("/m/Flat"), tfm::file::FileError::Ok);

    const std::vector<Movie> movies{
        makeMovieWithPath("Dune", "Dune (2021)/Dune (2021).mkv"),
        makeMovieWithPath("Alien", "Alien (1979)/VIDEO_TS/VTS_01_1.VOB"),
        makeMovieWithPath("Alpha", "Flat/Alpha.mkv"),
        makeMovieWithPath("Beta", "Flat/Beta.mkv")};

    NfoNamingPolicy pol{};
    pol.movieFilenames = {MovieNfoFilename::FilenameNfo, MovieNfoFilename::MovieNfo};
    pol.discPlacement = DiscNfoPlacement::DiscSubfolder;
    pol.skipGenericForMultiMovieDir = true;

    tfm::file::CancelToken cancel{};
    const BatchRunResult res{BatchMediaRunner::writeMovieNfos(
        fs, "/m", movies, cancel, {}, NfoWriteOpts{}, pol)};

    EXPECT_EQ(res.totalItems, 4U);
    EXPECT_EQ(res.succeeded, 4U);
    EXPECT_EQ(res.failed, 0U);

    // Single-movie dir gets both <stem>.nfo and movie.nfo.
    EXPECT_TRUE(fs.exists("/m/Dune (2021)/Dune (2021).nfo"));
    EXPECT_TRUE(fs.exists("/m/Dune (2021)/movie.nfo"));

    // DVD disc folder gets VIDEO_TS/VIDEO_TS.nfo and movie.nfo.
    EXPECT_TRUE(fs.exists("/m/Alien (1979)/VIDEO_TS/VIDEO_TS.nfo"));
    EXPECT_TRUE(fs.exists("/m/Alien (1979)/movie.nfo"));

    // Multi-movie flat dir gets per-movie <stem>.nfo and NO generic movie.nfo clobber!
    EXPECT_TRUE(fs.exists("/m/Flat/Alpha.nfo"));
    EXPECT_TRUE(fs.exists("/m/Flat/Beta.nfo"));
    EXPECT_FALSE(fs.exists("/m/Flat/movie.nfo"));
}

TEST(NfoNamingPolicyTest, MoviesConfigJsonRoundTripAndLegacyFallback) {
    MoviesConfig cfg{};
    cfg.nfoFilenames = {"<stem>.nfo", "movie.nfo", "disc"};
    cfg.discNfoPlacement = "movie-root";
    cfg.skipGenericNfoMultiMovie = false;

    const std::string json{MoviesConfig::toJson(cfg)};
    MoviesConfig loaded{};
    ASSERT_TRUE(MoviesConfig::fromJson(json, loaded));
    EXPECT_EQ(loaded.nfoFilenames, cfg.nfoFilenames);
    EXPECT_EQ(loaded.discNfoPlacement, "movie-root");
    EXPECT_FALSE(loaded.skipGenericNfoMultiMovie);

    const NfoNamingPolicy pol{loaded.toNfoNamingPolicy()};
    ASSERT_EQ(pol.movieFilenames.size(), 3U);
    EXPECT_EQ(pol.movieFilenames[0U], MovieNfoFilename::FilenameNfo);
    EXPECT_EQ(pol.movieFilenames[1U], MovieNfoFilename::MovieNfo);
    EXPECT_EQ(pol.movieFilenames[2U], MovieNfoFilename::DiscFolderNfo);
    EXPECT_EQ(pol.discPlacement, DiscNfoPlacement::MovieRoot);
    EXPECT_FALSE(pol.skipGenericForMultiMovieDir);

    // Legacy fallback when nfoFilenames is empty.
    MoviesConfig legacy{};
    legacy.nfoFilenames.clear();
    legacy.nfoFilename = "movie.nfo";
    const NfoNamingPolicy legPol{legacy.toNfoNamingPolicy()};
    ASSERT_EQ(legPol.movieFilenames.size(), 1U);
    EXPECT_EQ(legPol.movieFilenames[0U], MovieNfoFilename::MovieNfo);
}

} // namespace
