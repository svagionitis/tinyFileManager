/// @file TestCatalogExporter.cpp
/// @brief Zero-heap, XSS/CSV-injection/JSON escaping, custom template, and atomic file export tests.
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "CatalogExporter.h"
#include "FileClassifier.h"
#include "FileScanner.h"
#include "FileTypes.h"
#include "FileValueObjects.h"
#include "MediaEntities.h"
#include "MediaValueObjects.h"
#include "MockFileSystem.h"
#include "ZeroHeapGuard.h"

namespace {

using tfm::file::FileError;
using tfm::file::FileSize;
using tfm::file::MediaFileKind;
using tfm::file::RelativePath;
using tfm::file::ScannedEntry;
using tfm::media::CatalogExporter;
using tfm::media::ExportCatalogKind;
using tfm::media::ExportFormat;
using tfm::media::ExportOptions;
using tfm::media::ExportRow;
using tfm::media::MediaFile;
using tfm::media::Movie;
using tfm::media::RatingEntry;
using tfm::media::RatingScore;
using tfm::media::ReleaseYear;
using tfm::media::Song;
using tfm::media::TvShow;
using tfm::test::MockFileSystem;

TEST(TestCatalogExporter, ParseFormatAndNeedsCsvQuotingAreZeroHeap) {
    tfm::test::ZeroHeapGuard guard{};

    ExportFormat fmt{ExportFormat::Csv};
    EXPECT_TRUE(CatalogExporter::parseFormat("CSV", fmt));
    EXPECT_EQ(fmt, ExportFormat::Csv);
    EXPECT_TRUE(CatalogExporter::parseFormat("md", fmt));
    EXPECT_EQ(fmt, ExportFormat::Markdown);
    EXPECT_TRUE(CatalogExporter::parseFormat("markdown", fmt));
    EXPECT_EQ(fmt, ExportFormat::Markdown);
    EXPECT_TRUE(CatalogExporter::parseFormat("html", fmt));
    EXPECT_EQ(fmt, ExportFormat::Html);
    EXPECT_TRUE(CatalogExporter::parseFormat("json", fmt));
    EXPECT_EQ(fmt, ExportFormat::Json);
    EXPECT_TRUE(CatalogExporter::parseFormat("custom", fmt));
    EXPECT_EQ(fmt, ExportFormat::CustomTemplate);
    EXPECT_FALSE(CatalogExporter::parseFormat("xml", fmt));

    EXPECT_FALSE(CatalogExporter::needsCsvQuoting("Dune", true));
    EXPECT_TRUE(CatalogExporter::needsCsvQuoting("=CMD()", true));
    EXPECT_FALSE(CatalogExporter::needsCsvQuoting("=CMD()", false));
    EXPECT_TRUE(CatalogExporter::needsCsvQuoting("a,b", false));
    EXPECT_TRUE(CatalogExporter::needsCsvQuoting("a\"b", false));
}

TEST(TestCatalogExporter, EscapesCsvInjectionHtmlXssMarkdownPipesAndJsonControls) {
    // OWASP CSV formula injection neutralization.
    EXPECT_EQ(CatalogExporter::escapeCsv("=SUM(A1:A2)", true), "\"'=SUM(A1:A2)\"");
    EXPECT_EQ(CatalogExporter::escapeCsv("+1+2", true), "\"'+1+2\"");
    EXPECT_EQ(CatalogExporter::escapeCsv("He said \"hi\", yes", true), "\"He said \"\"hi\"\", yes\"");

    // HTML XSS entity escaping.
    EXPECT_EQ(CatalogExporter::escapeHtml("<script>alert(\"x\" & 'y')</script>"),
              "&lt;script&gt;alert(&quot;x&quot; &amp; &#39;y&#39;)&lt;/script&gt;");

    // Markdown table pipe and newline sanitization.
    EXPECT_EQ(CatalogExporter::escapeMarkdown("A | B\nC\\D"), "A \\| B C\\\\D");

    // JSON RFC 8259 control byte escaping.
    const std::string ctrl{"A\"B\\C\n\x01"};
    EXPECT_EQ(CatalogExporter::escapeJson(ctrl), "A\\\"B\\\\C\\n\\u0001");
}

TEST(TestCatalogExporter, RendersAllFourCatalogsFormatsCustomTemplatesAndAtomicFile) {
    Movie m{};
    m.title = "Dune <Part 1>";
    m.year = ReleaseYear::create(2021U);
    m.genres = {"Sci-Fi", "Drama"};
    m.watched = true;
    RatingEntry re{};
    re.source = "imdb";
    re.score = RatingScore::create(8.5F);
    re.isDefault = true;
    m.ratings.push_back(re);
    MediaFile mf{};
    mf.relativePath = "Dune.mkv";
    mf.kind = MediaFileKind::Video;
    mf.size = FileSize{2048U};
    m.files.push_back(mf);

    const std::vector<ExportRow> movieRows{CatalogExporter::fromMovies({m})};
    ASSERT_EQ(movieRows.size(), 1U);
    EXPECT_EQ(movieRows[0].rating, "8.5");
    EXPECT_EQ(movieRows[0].watched, "Yes");

    // HTML escapes title safely.
    ExportOptions opts{};
    opts.format = ExportFormat::Html;
    opts.documentTitle = "My <Movies>";
    std::string out{};
    ASSERT_TRUE(CatalogExporter::render(movieRows, opts, out));
    EXPECT_NE(out.find("Dune &lt;Part 1&gt;"), std::string::npos);
    EXPECT_EQ(out.find("<Part 1>"), std::string::npos);

    // Markdown table & JSON array.
    opts.format = ExportFormat::Markdown;
    ASSERT_TRUE(CatalogExporter::render(movieRows, opts, out));
    EXPECT_NE(out.find("| Dune <Part 1> | 2021 |"), std::string::npos);

    opts.format = ExportFormat::Json;
    ASSERT_TRUE(CatalogExporter::render(movieRows, opts, out));
    EXPECT_NE(out.find("\"count\":1"), std::string::npos);
    EXPECT_NE(out.find("\"sizeBytes\":2048"), std::string::npos);

    // Custom template with tokens, unclosed token literal, and oversized template rejection.
    opts.format = ExportFormat::CustomTemplate;
    opts.customTemplate.header = "Total: ${count}\n";
    opts.customTemplate.row = "${index}. ${title} (${year}) [${unknown}] ${unclosed";
    opts.customTemplate.escapeFormat = ExportFormat::Markdown;
    ASSERT_TRUE(CatalogExporter::render(movieRows, opts, out));
    EXPECT_NE(out.find("Total: 1\n1. Dune <Part 1> (2021) [] ${unclosed\n"), std::string::npos);

    // Empty row template and oversized template (> 64 KiB) rejected cleanly.
    opts.customTemplate.row.clear();
    EXPECT_FALSE(CatalogExporter::render(movieRows, opts, out));
    opts.customTemplate.row.assign(CatalogExporter::kMaxTemplateBytes + 16U, 'x');
    EXPECT_FALSE(CatalogExporter::render(movieRows, opts, out));

    // Adapters for Shows, Songs, Files + atomic exportToFile.
    TvShow sh{};
    sh.title = "Andor";
    EXPECT_EQ(CatalogExporter::fromShows({sh}).size(), 1U);
    Song sg{};
    sg.title = "Time";
    EXPECT_EQ(CatalogExporter::fromSongs({sg}).size(), 1U);
    tfm::file::FileStat fStat{};
    fStat.sizeBytes = 12U;
    ScannedEntry se{RelativePath::create("doc.txt").value(), fStat, MediaFileKind::Other};
    EXPECT_EQ(CatalogExporter::fromFiles({se}).size(), 1U);

    MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/exports"), FileError::Ok);
    opts.format = ExportFormat::Csv;
    ASSERT_EQ(CatalogExporter::exportToFile(fs, "/exports/movies.csv", movieRows, opts),
              FileError::Ok);
    EXPECT_TRUE(fs.exists("/exports/movies.csv"));
    EXPECT_EQ(CatalogExporter::exportToFile(fs, "", movieRows, opts), FileError::InvalidPath);
}

} // namespace
