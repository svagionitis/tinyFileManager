/// @file TestScraperConfig.cpp
/// @brief Edge-case, fault-injection, redaction, and zero-heap tests for ScraperConfig schema & store.
#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "AniDbScraper.h"
#include "AppConfig.h"
#include "FanartScraper.h"
#include "IHttpClient.h"
#include "ImdbScraper.h"
#include "MetadataMerge.h"
#include "MockFileSystem.h"
#include "MpdbScraper.h"
#include "OpenSubtitlesScraper.h"
#include "ScraperConfigSchema.h"
#include "ScraperConfigStore.h"
#include "ScraperRegistry.h"
#include "ScraperTypes.h"
#include "TmdbScraper.h"
#include "TraktScraper.h"
#include "TvdbScraper.h"
#include "ZeroHeapGuard.h"

namespace tfm::scraper {
namespace {

class NullHttpClient final : public IHttpClient {
public:
    [[nodiscard]] bool get(const HttpRequest& /*req*/, HttpResponse& outResp) override {
        outResp = HttpResponse{};
        return false;
    }
};

class RecordingHttpClient final : public IHttpClient {
public:
    std::vector<std::string> urls{};
    std::vector<HttpRequest> requests{};
    std::string responseBody{"{}"};

    [[nodiscard]] bool get(const HttpRequest& req, HttpResponse& outResp) override {
        urls.push_back(req.url);
        requests.push_back(req);
        outResp = HttpResponse{};
        outResp.statusCode = 200;
        outResp.body = responseBody;
        return true;
    }
};

std::vector<ScraperOptionDef> makeRichSchema() {
    std::vector<ScraperOptionDef> schema{};

    ScraperOptionDef hdr{};
    hdr.key = "section.general";
    hdr.label = "General";
    hdr.type = ScraperOptionType::SectionLabel;
    schema.push_back(hdr);

    ScraperOptionDef textDef{};
    textDef.key = "username";
    textDef.label = "Username";
    textDef.type = ScraperOptionType::Text;
    textDef.defaultValue = ScraperOptionValue::makeText("guest");
    schema.push_back(textDef);

    ScraperOptionDef secretDef{};
    secretDef.key = "pin";
    secretDef.label = "PIN";
    secretDef.type = ScraperOptionType::Secret;
    secretDef.defaultValue = ScraperOptionValue::makeSecret("");
    schema.push_back(secretDef);

    ScraperOptionDef boolDef{};
    boolDef.key = "includeAdult";
    boolDef.label = "Include Adult";
    boolDef.type = ScraperOptionType::Bool;
    boolDef.defaultValue = ScraperOptionValue::makeBool(false);
    schema.push_back(boolDef);

    ScraperOptionDef intDef{};
    intDef.key = "maxKeywordCount";
    intDef.label = "Max Keywords";
    intDef.type = ScraperOptionType::Int;
    intDef.defaultValue = ScraperOptionValue::makeInt(5);
    intDef.minInt = 0;
    intDef.maxInt = 100;
    schema.push_back(intDef);

    ScraperOptionDef selDef{};
    selDef.key = "subtitleFormat";
    selDef.label = "Format";
    selDef.type = ScraperOptionType::Select;
    selDef.choices = {"srt", "sub", "ass"};
    selDef.defaultValue = ScraperOptionValue::makeSelect("srt");
    schema.push_back(selDef);

    ScraperOptionDef multiDef{};
    multiDef.key = "fallbackScrapers";
    multiDef.label = "Fallbacks";
    multiDef.type = ScraperOptionType::MultiSelect;
    multiDef.choices = {"tmdb", "imdb", "tvdb", "omdb"};
    multiDef.defaultValue = ScraperOptionValue::makeList({"imdb"});
    schema.push_back(multiDef);

    return schema;
}

TEST(ScraperConfigSchemaTest, ValidatesOptionKeysBoundaries) {
    EXPECT_TRUE(isValidOptionKey("a"));
    EXPECT_TRUE(isValidOptionKey("max_keyword-count.v2"));
    EXPECT_TRUE(isValidOptionKey(std::string(ScraperOptionDef::kMaxKeyLen, 'k')));

    EXPECT_FALSE(isValidOptionKey(""));
    EXPECT_FALSE(isValidOptionKey(std::string(ScraperOptionDef::kMaxKeyLen + 1U, 'k')));
    EXPECT_FALSE(isValidOptionKey("has space"));
    EXPECT_FALSE(isValidOptionKey("dir/key"));
    EXPECT_FALSE(isValidOptionKey("dir\\key"));
    EXPECT_FALSE(isValidOptionKey("bad!char"));
    EXPECT_FALSE(isValidOptionKey(std::string_view{"a\0b", 3U}));
}

TEST(ScraperConfigSchemaTest, ValidateSchemaRejectsMalformedDefs) {
    EXPECT_TRUE(validateSchema({}));
    EXPECT_TRUE(validateSchema(makeRichSchema()));

    // Duplicate key.
    {
        auto schema{makeRichSchema()};
        schema.push_back(schema[1U]);
        EXPECT_FALSE(validateSchema(schema));
    }
    // Over max defs.
    {
        std::vector<ScraperOptionDef> tooMany{};
        for (std::size_t i{0U}; i <= ScraperOptionDef::kMaxDefsPerProvider; ++i) {
            ScraperOptionDef d{};
            d.key = "k" + std::to_string(i);
            d.type = ScraperOptionType::Bool;
            d.defaultValue = ScraperOptionValue::makeBool(false);
            tooMany.push_back(d);
        }
        EXPECT_FALSE(validateSchema(tooMany));
    }
    // Invalid Int bounds (min > max).
    {
        ScraperOptionDef d{};
        d.key = "count";
        d.type = ScraperOptionType::Int;
        d.minInt = 10;
        d.maxInt = 5;
        d.defaultValue = ScraperOptionValue::makeInt(7);
        EXPECT_FALSE(validateSchema({d}));
    }
    // Select with duplicate choice.
    {
        ScraperOptionDef d{};
        d.key = "fmt";
        d.type = ScraperOptionType::Select;
        d.choices = {"srt", "srt"};
        d.defaultValue = ScraperOptionValue::makeSelect("srt");
        EXPECT_FALSE(validateSchema({d}));
    }
    // Select with default not in choices.
    {
        ScraperOptionDef d{};
        d.key = "fmt";
        d.type = ScraperOptionType::Select;
        d.choices = {"srt", "sub"};
        d.defaultValue = ScraperOptionValue::makeSelect("vtt");
        EXPECT_FALSE(validateSchema({d}));
    }
    // Text default exceeding kMaxTextBytes.
    {
        ScraperOptionDef d{};
        d.key = "note";
        d.type = ScraperOptionType::Text;
        d.defaultValue = ScraperOptionValue::makeText(
            std::string(ScraperOptionDef::kMaxTextBytes + 1U, 'x'));
        EXPECT_FALSE(validateSchema({d}));
    }
    // MultiSelect with empty choices.
    {
        ScraperOptionDef d{};
        d.key = "tags";
        d.type = ScraperOptionType::MultiSelect;
        d.defaultValue = ScraperOptionValue::makeList({});
        EXPECT_FALSE(validateSchema({d}));
    }
}

TEST(ScraperConfigSchemaTest, NormalizeClampsIntsAndDedupsMultiSelect) {
    const auto schema{makeRichSchema()};
    const ScraperOptionDef& intDef{schema[4U]};
    const ScraperOptionDef& selDef{schema[5U]};
    const ScraperOptionDef& multiDef{schema[6U]};

    ScraperOptionValue out{};
    EXPECT_FALSE(normalizeOptVal(intDef, ScraperOptionValue::makeInt(-5), out));
    EXPECT_EQ(out.intValue, 0);
    EXPECT_FALSE(normalizeOptVal(intDef, ScraperOptionValue::makeInt(999), out));
    EXPECT_EQ(out.intValue, 100);
    EXPECT_TRUE(normalizeOptVal(intDef, ScraperOptionValue::makeInt(42), out));
    EXPECT_EQ(out.intValue, 42);

    // Select rejects unknown and falls back to default.
    EXPECT_FALSE(normalizeOptVal(selDef, ScraperOptionValue::makeSelect("mkv"), out));
    EXPECT_EQ(out.textValue, "srt");

    // MultiSelect drops unknown entries and removes duplicates.
    EXPECT_FALSE(normalizeOptVal(
        multiDef,
        ScraperOptionValue::makeList({"imdb", "bogus", "tmdb", "imdb"}),
        out));
    ASSERT_EQ(out.listValue.size(), 2U);
    EXPECT_EQ(out.listValue[0U], "imdb");
    EXPECT_EQ(out.listValue[1U], "tmdb");

    // Type mismatch falls back to default.
    EXPECT_FALSE(normalizeOptVal(intDef, ScraperOptionValue::makeBool(true), out));
    EXPECT_EQ(out.intValue, 5);
}

TEST(ScraperConfigStoreTest, TypedGettersAreZeroHeapAndHandleMismatches) {
    const auto schema{makeRichSchema()};
    ScraperConfig cfg{ScraperConfigStore::defaultsFor("tmdb", schema)};
    cfg.options["includeAdult"] = ScraperOptionValue::makeBool(true);
    cfg.options["maxKeywordCount"] = ScraperOptionValue::makeInt(25);
    cfg.options["username"] = ScraperOptionValue::makeText("alice");
    cfg.options["pin"] = ScraperOptionValue::makeSecret("9876");
    cfg.options["subtitleFormat"] = ScraperOptionValue::makeSelect("ass");

    {
        tfm::test::ZeroHeapGuard guard{};
        EXPECT_TRUE(cfg.getBool("includeAdult", false));
        EXPECT_FALSE(cfg.getBool("missing", false));
        EXPECT_TRUE(cfg.getBool("username", true)); // wrong type -> fallback

        EXPECT_EQ(cfg.getInt("maxKeywordCount", -1), 25);
        EXPECT_EQ(cfg.getInt("missing", -1), -1);
        EXPECT_EQ(cfg.getInt("includeAdult", 7), 7); // wrong type -> fallback

        EXPECT_EQ(cfg.getString("username", "none"), "alice");
        EXPECT_EQ(cfg.getString("pin", "none"), "9876");
        EXPECT_EQ(cfg.getString("subtitleFormat", "none"), "ass");
        EXPECT_EQ(cfg.getString("missing", "none"), "none");
        EXPECT_EQ(cfg.getString("includeAdult", "none"), "none"); // wrong type

        const auto* list{cfg.getList("fallbackScrapers")};
        EXPECT_NE(list, nullptr);
        EXPECT_EQ(cfg.getList("missing"), nullptr);
        EXPECT_EQ(cfg.getList("username"), nullptr);
        if (tfm::test::ZeroHeapGuard::isSupported()) {
            EXPECT_EQ(guard.allocCount(), 0U);
        }
    }
}

TEST(ScraperConfigStoreTest, RejectsPathTraversalAndInvalidProviderIds) {
    ScraperConfigStore store{"data/scrapers"};
    std::string path{};

    EXPECT_TRUE(store.configPathFor("tmdb", path));
    EXPECT_EQ(path, "data/scrapers/tmdb.json");

    ScraperConfigStore trailing{"data/scrapers/"};
    EXPECT_TRUE(trailing.configPathFor("next_episode", path));
    EXPECT_EQ(path, "data/scrapers/next_episode.json");

    EXPECT_FALSE(store.configPathFor("", path));
    EXPECT_FALSE(store.configPathFor("../evil", path));
    EXPECT_FALSE(store.configPathFor("sub/tmdb", path));
    EXPECT_FALSE(store.configPathFor("TMDB", path));
    EXPECT_FALSE(store.configPathFor(std::string(33U, 'a'), path));
    EXPECT_FALSE(store.configPathFor(std::string_view{"tm\0db", 5U}, path));

    ScraperConfigStore emptyDir{""};
    EXPECT_FALSE(emptyDir.configPathFor("tmdb", path));
}

TEST(ScraperConfigStoreTest, RoundTripsAllTypesAndRedactsSecrets) {
    const auto schema{makeRichSchema()};
    tfm::test::MockFileSystem fs{};
    ScraperConfigStore store{"/cfg/scrapers"};

    // Missing file returns defaults with Ok.
    ScraperConfig loaded{};
    EXPECT_EQ(store.load(fs, "tmdb", schema, loaded), tfm::file::FileError::Ok);
    EXPECT_EQ(loaded.getString("username"), "guest");
    EXPECT_EQ(loaded.getInt("maxKeywordCount"), 5);

    // Save custom values including quotes/newlines/secrets.
    ScraperConfig custom{ScraperConfigStore::defaultsFor("tmdb", schema)};
    custom.apiKey = ApiKey{"super-secret-api-key"};
    custom.baseUrl = "https://proxy.example.com/tmdb";
    custom.timeoutMs = 15000U;
    custom.options["username"] = ScraperOptionValue::makeText("bob \"admin\"\nline2");
    custom.options["pin"] = ScraperOptionValue::makeSecret("4321");
    custom.options["includeAdult"] = ScraperOptionValue::makeBool(true);
    custom.options["maxKeywordCount"] = ScraperOptionValue::makeInt(42);
    custom.options["subtitleFormat"] = ScraperOptionValue::makeSelect("sub");
    custom.options["fallbackScrapers"] = ScraperOptionValue::makeList({"tvdb", "omdb"});

    ASSERT_EQ(store.save(fs, schema, custom), tfm::file::FileError::Ok);

    // Redacted JSON must never contain raw secrets.
    const std::string redacted{ScraperConfigStore::toRedactedJson(custom, schema)};
    EXPECT_EQ(redacted.find("super-secret-api-key"), std::string::npos);
    EXPECT_EQ(redacted.find("4321"), std::string::npos);
    EXPECT_NE(redacted.find("<REDACTED>"), std::string::npos);
    EXPECT_EQ(redacted.find("section.general"), std::string::npos);

    // Empty secrets render as <EMPTY>.
    const ScraperConfig defaults{ScraperConfigStore::defaultsFor("tmdb", schema)};
    const std::string emptyRedacted{ScraperConfigStore::toRedactedJson(defaults, schema)};
    EXPECT_NE(emptyRedacted.find("<EMPTY>"), std::string::npos);

    // Reload verifies exact round-trip.
    ScraperConfig reloaded{};
    ASSERT_EQ(store.load(fs, "tmdb", schema, reloaded), tfm::file::FileError::Ok);
    EXPECT_EQ(reloaded.apiKey.raw(), "super-secret-api-key");
    EXPECT_EQ(reloaded.baseUrl, "https://proxy.example.com/tmdb");
    EXPECT_EQ(reloaded.timeoutMs, 15000U);
    EXPECT_EQ(reloaded.getString("username"), "bob \"admin\"\nline2");
    EXPECT_EQ(reloaded.getString("pin"), "4321");
    EXPECT_TRUE(reloaded.getBool("includeAdult"));
    EXPECT_EQ(reloaded.getInt("maxKeywordCount"), 42);
    EXPECT_EQ(reloaded.getString("subtitleFormat"), "sub");
    const auto* fbs{reloaded.getList("fallbackScrapers")};
    ASSERT_NE(fbs, nullptr);
    ASSERT_EQ(fbs->size(), 2U);
    EXPECT_EQ((*fbs)[0U], "tvdb");
    EXPECT_EQ((*fbs)[1U], "omdb");

    // Reset restores defaults.
    ASSERT_EQ(store.reset(fs, "tmdb", schema), tfm::file::FileError::Ok);
    ScraperConfig afterReset{};
    ASSERT_EQ(store.load(fs, "tmdb", schema, afterReset), tfm::file::FileError::Ok);
    EXPECT_TRUE(afterReset.apiKey.empty());
    EXPECT_EQ(afterReset.getString("username"), "guest");
    EXPECT_FALSE(afterReset.getBool("includeAdult"));
}

TEST(ScraperConfigStoreTest, FaultInjectionRejectsCorruptAndOversizedJson) {
    const auto schema{makeRichSchema()};
    ScraperConfig out{};

    EXPECT_FALSE(ScraperConfigStore::fromJson("", "tmdb", schema, out));
    EXPECT_FALSE(ScraperConfigStore::fromJson(
        std::string(ScraperConfigStore::kMaxConfigBytes + 1U, ' '), "tmdb", schema, out));
    EXPECT_FALSE(ScraperConfigStore::fromJson("[]", "tmdb", schema, out));
    EXPECT_FALSE(ScraperConfigStore::fromJson("{bad", "tmdb", schema, out));
    EXPECT_FALSE(ScraperConfigStore::fromJson(
        R"({"version": 2, "providerId": "tmdb"})", "tmdb", schema, out));
    EXPECT_FALSE(ScraperConfigStore::fromJson(
        R"({"version": 1, "providerId": "imdb"})", "tmdb", schema, out));
    EXPECT_FALSE(ScraperConfigStore::fromJson(
        R"({"version": 1, "providerId": "tmdb", "timeoutMs": 0})", "tmdb", schema, out));
    EXPECT_FALSE(ScraperConfigStore::fromJson(
        R"({"version": 1, "providerId": "tmdb", "options": []})", "tmdb", schema, out));
    EXPECT_FALSE(ScraperConfigStore::fromJson(
        R"({"version": 1, "providerId": "tmdb", "options": {"includeAdult": "yes"}})",
        "tmdb", schema, out));
    EXPECT_FALSE(ScraperConfigStore::fromJson(
        R"({"version": 1, "providerId": "tmdb", "options": {"subtitleFormat": "invalid"}})",
        "tmdb", schema, out));
    EXPECT_FALSE(ScraperConfigStore::fromJson(
        R"({"version": 1, "providerId": "tmdb", "options": {"maxKeywordCount": "five"}})",
        "tmdb", schema, out));
    EXPECT_FALSE(ScraperConfigStore::fromJson(
        R"({"version": 1, "providerId": "tmdb", "options": {"fallbackScrapers": [1, 2]}})",
        "tmdb", schema, out));

    // Corrupt file on disk surfaces IoError.
    tfm::test::MockFileSystem fs{};
    ASSERT_EQ(fs.createDirs("/cfg/scrapers"), tfm::file::FileError::Ok);
    const std::string corrupt{"{corrupt"};
    std::vector<std::uint8_t> corruptBytes{};
    corruptBytes.reserve(corrupt.size());
    for (const char ch : corrupt) {
        corruptBytes.push_back(static_cast<std::uint8_t>(ch));
    }
    ASSERT_EQ(fs.writeAtomic("/cfg/scrapers/tmdb.json", corruptBytes), tfm::file::FileError::Ok);
    ScraperConfigStore store{"/cfg/scrapers"};
    EXPECT_EQ(store.load(fs, "tmdb", schema, out), tfm::file::FileError::IoError);

    // Invalid providerId on save/load surfaces InvalidPath.
    ScraperConfig bad{};
    bad.providerId = "../escape";
    EXPECT_EQ(store.save(fs, schema, bad), tfm::file::FileError::InvalidPath);
    EXPECT_EQ(store.load(fs, "../escape", schema, out), tfm::file::FileError::InvalidPath);
}

TEST(ScraperConfigStoreTest, AllRegisteredProvidersExposeValidSchema) {
    NullHttpClient http{};
    ScraperRegistry registry{};
    registry.registerBuiltins(http);

    const auto providers{registry.listAll()};
    EXPECT_EQ(providers.size(), 32U);

    for (const auto& provider : providers) {
        ASSERT_NE(provider, nullptr);
        const auto schema{provider->configSchema()};
        EXPECT_TRUE(validateSchema(schema)) << "Invalid schema for provider: " << provider->id().str();

        const ScraperConfig defaults{ScraperConfigStore::defaultsFor(provider->id().str(), schema)};
        EXPECT_EQ(defaults.providerId, provider->id().str());
        provider->configure(defaults);
    }
}

TEST(ScraperConfigStoreTest, EightProvidersRoundTripRedactAndClampBounds) {
    NullHttpClient http{};
    ScraperRegistry registry{};
    registry.registerBuiltins(http);

    const std::vector<std::string> configurable{
        "tmdb", "tvdb", "imdb", "anidb", "fanart", "mpdb", "trakt", "opensubtitles"
    };

    tfm::test::MockFileSystem fs{};
    ScraperConfigStore store{"/cfg/scrapers"};

    for (const std::string& slug : configurable) {
        const auto provider{registry.findById(slug)};
        ASSERT_NE(provider, nullptr) << "Missing provider: " << slug;

        const auto schema{provider->configSchema()};
        ASSERT_FALSE(schema.empty()) << "Expected non-empty schema for: " << slug;
        ASSERT_TRUE(validateSchema(schema)) << "Invalid schema for: " << slug;

        ScraperConfig cfg{ScraperConfigStore::defaultsFor(slug, schema)};
        cfg.apiKey = ApiKey{"api-secret-" + slug};
        for (const ScraperOptionDef& def : schema) {
            if (def.type == ScraperOptionType::Secret) {
                cfg.options[def.key] = ScraperOptionValue::makeSecret("opt-secret-" + def.key);
            } else if (def.type == ScraperOptionType::Int) {
                // Deliberately exceed maxInt to verify load-time clamping.
                cfg.options[def.key] = ScraperOptionValue::makeInt(def.maxInt + 50);
            } else if (def.type == ScraperOptionType::Bool) {
                cfg.options[def.key] = ScraperOptionValue::makeBool(!def.defaultValue.boolValue);
            }
        }

        ASSERT_EQ(store.save(fs, schema, cfg), tfm::file::FileError::Ok) << slug;

        const std::string redacted{ScraperConfigStore::toRedactedJson(cfg, schema)};
        EXPECT_EQ(redacted.find("api-secret-" + slug), std::string::npos) << slug;
        for (const ScraperOptionDef& def : schema) {
            if (def.type == ScraperOptionType::Secret) {
                EXPECT_EQ(redacted.find("opt-secret-" + def.key), std::string::npos) << slug;
            }
        }

        ScraperConfig reloaded{};
        ASSERT_EQ(store.load(fs, slug, schema, reloaded), tfm::file::FileError::Ok) << slug;
        EXPECT_EQ(reloaded.apiKey.raw(), "api-secret-" + slug) << slug;
        for (const ScraperOptionDef& def : schema) {
            if (def.type == ScraperOptionType::Secret) {
                EXPECT_EQ(reloaded.getString(def.key), "opt-secret-" + def.key) << slug;
            } else if (def.type == ScraperOptionType::Int && (def.minInt < def.maxInt)) {
                EXPECT_EQ(reloaded.getInt(def.key), def.maxInt) << slug;
            } else if (def.type == ScraperOptionType::Bool) {
                EXPECT_EQ(reloaded.getBool(def.key), !def.defaultValue.boolValue) << slug;
            }
        }
    }
}

TEST(ScraperProviderOptionsTest, TmdbAlternateServerAndIncludeAdultAffectUrl) {
    RecordingHttpClient http{};
    http.responseBody = R"({"results":[]})";
    TmdbScraper tmdb{http};

    ScraperConfig cfg{ScraperConfigStore::defaultsFor("tmdb", tmdb.configSchema())};
    cfg.apiKey = ApiKey{"k123"};
    tmdb.configure(cfg);

    ScraperQuery q{};
    q.title = "Heat";
    std::vector<SearchResult> results{};
    (void)tmdb.search(q, results);
    ASSERT_EQ(http.urls.size(), 1U);
    EXPECT_NE(http.urls[0U].find("https://api.themoviedb.org/3/"), std::string::npos);
    EXPECT_EQ(http.urls[0U].find("include_adult=true"), std::string::npos);

    cfg.options["alternateServer"] = ScraperOptionValue::makeBool(true);
    cfg.options["includeAdult"] = ScraperOptionValue::makeBool(true);
    tmdb.configure(cfg);
    (void)tmdb.search(q, results);
    ASSERT_EQ(http.urls.size(), 2U);
    EXPECT_NE(http.urls[1U].find("https://api.tmdb.org/3/"), std::string::npos);
    EXPECT_NE(http.urls[1U].find("&include_adult=true"), std::string::npos);

    // Explicit baseUrl takes precedence over alternateServer.
    cfg.baseUrl = "https://custom.local/3";
    tmdb.configure(cfg);
    (void)tmdb.search(q, results);
    ASSERT_EQ(http.urls.size(), 3U);
    EXPECT_NE(http.urls[2U].find("https://custom.local/3/"), std::string::npos);
}

TEST(ScraperProviderOptionsTest, FanartClientKeyAndLegacyLogoOption) {
    RecordingHttpClient http{};
    http.responseBody =
        R"({"hdmovielogo":[{"url":"https://img/hd.png"}],"movielogo":[{"url":"https://img/old.png"}]})";
    FanartScraper fanart{http};

    ScraperConfig cfg{ScraperConfigStore::defaultsFor("fanart", fanart.configSchema())};
    cfg.apiKey = ApiKey{"fk"};
    fanart.configure(cfg);

    const tfm::media::ExternalId id{"603", tfm::media::ExternalProvider::Tmdb, true};
    std::vector<tfm::media::ArtworkRef> art{};
    ASSERT_EQ(fanart.fetchArtwork(id, ScraperMediaKind::Movie, ScrapeOptions::withLanguage(LanguageCode::english()), art),
              ScraperError::Ok);
    ASSERT_EQ(http.urls.size(), 1U);
    EXPECT_EQ(http.urls[0U].find("client_key="), std::string::npos);
    EXPECT_EQ(art.size(), 1U);

    cfg.options["clientKey"] = ScraperOptionValue::makeSecret("ck+val");
    cfg.options["fetchOldClearLogo"] = ScraperOptionValue::makeBool(true);
    fanart.configure(cfg);
    ASSERT_EQ(fanart.fetchArtwork(id, ScraperMediaKind::Movie, ScrapeOptions::withLanguage(LanguageCode::english()), art),
              ScraperError::Ok);
    ASSERT_EQ(http.urls.size(), 2U);
    EXPECT_NE(http.urls[1U].find("&client_key=ck%2Bval"), std::string::npos);
    EXPECT_EQ(art.size(), 2U);
}

TEST(ScraperProviderOptionsTest, OpenSubtitlesFlagsAppendQueryParams) {
    RecordingHttpClient http{};
    http.responseBody = R"({"data":[]})";
    OpenSubtitlesScraper osub{http};

    ScraperConfig cfg{ScraperConfigStore::defaultsFor("opensubtitles", osub.configSchema())};
    cfg.apiKey = ApiKey{"ok"};
    osub.configure(cfg);

    SubtitleQuery q{};
    q.title = "Inception";
    q.searchMode = SubtitleSearchMode::NameOnly;
    std::vector<SubtitleResult> subs{};
    (void)osub.searchByQuery(q, subs);
    ASSERT_EQ(http.urls.size(), 1U);
    EXPECT_EQ(http.urls[0U].find("trusted_sources="), std::string::npos);
    EXPECT_EQ(http.urls[0U].find("ai_translated="), std::string::npos);
    EXPECT_EQ(http.urls[0U].find("machine_translated="), std::string::npos);

    cfg.options["trustedSources"] = ScraperOptionValue::makeBool(true);
    cfg.options["aiTranslated"] = ScraperOptionValue::makeBool(true);
    cfg.options["machineTranslated"] = ScraperOptionValue::makeBool(true);
    osub.configure(cfg);
    (void)osub.searchByQuery(q, subs);
    ASSERT_EQ(http.urls.size(), 2U);
    EXPECT_NE(http.urls[1U].find("trusted_sources=only"), std::string::npos);
    EXPECT_NE(http.urls[1U].find("ai_translated=include"), std::string::npos);
    EXPECT_NE(http.urls[1U].find("machine_translated=include"), std::string::npos);
}

TEST(ScraperProviderOptionsTest, AppConfigProxyAndTimeoutRoundTripAndClamp) {
    tfm::media::AppConfig cfg{};
    cfg.httpProxyUrl = "http://127.0.0.1:8080";
    cfg.httpTimeoutMs = 25000U;

    const std::string json{tfm::media::AppConfig::toJson(cfg)};
    tfm::media::AppConfig parsed{};
    ASSERT_TRUE(tfm::media::AppConfig::fromJson(json, parsed));
    EXPECT_EQ(parsed.httpProxyUrl, "http://127.0.0.1:8080");
    EXPECT_EQ(parsed.httpTimeoutMs, 25000U);

    // Zero timeout clamps back to default 10000 ms.
    ASSERT_TRUE(tfm::media::AppConfig::fromJson(
        R"({"version":1,"httpTimeoutMs":0})", parsed));
    EXPECT_EQ(parsed.httpTimeoutMs, 10000U);
}

TEST(ScraperProviderOptionsTest, ImdbSearchFiltersTvMovieShortAndVideoGame) {
    RecordingHttpClient http{};
    http.responseBody = R"({"d":[
        {"id":"tt1","l":"Main Feature","q":"feature","y":2020},
        {"id":"tt2","l":"TV Special","q":"TV movie","y":2021},
        {"id":"tt3","l":"Short Film","q":"short","y":2022},
        {"id":"tt4","l":"Game Tie-in","q":"video game","y":2023}
    ]})";
    ImdbScraper imdb{http};

    ScraperConfig cfg{ScraperConfigStore::defaultsFor("imdb", imdb.configSchema())};
    imdb.configure(cfg);

    ScraperQuery q{};
    q.title = "Main";
    std::vector<SearchResult> results{};
    ASSERT_EQ(imdb.search(q, results), ScraperError::Ok);
    ASSERT_EQ(results.size(), 1U);
    EXPECT_EQ(results[0U].externalId.id, "tt1");

    cfg.options["includeTvMovie"] = ScraperOptionValue::makeBool(true);
    cfg.options["includeShort"] = ScraperOptionValue::makeBool(true);
    cfg.options["includeVideoGame"] = ScraperOptionValue::makeBool(true);
    imdb.configure(cfg);
    ASSERT_EQ(imdb.search(q, results), ScraperError::Ok);
    EXPECT_EQ(results.size(), 4U);
}

TEST(ScraperProviderOptionsTest, AniDbFiltersByTagWeightAndCapsCount) {
    RecordingHttpClient http{};
    http.responseBody = R"(<anime id="1">
        <titles><title type="main" xml:lang="x-jat">Akira</title></titles>
        <tags>
            <tag weight="600"><name>cyberpunk</name></tag>
            <tag weight="100"><name>minor</name></tag>
            <tag weight="500"><name>sci-fi</name></tag>
            <tag weight="400"><name>action</name></tag>
        </tags>
    </anime>)";
    AniDbScraper anidb{http};

    ScraperConfig cfg{ScraperConfigStore::defaultsFor("anidb", anidb.configSchema())};
    cfg.apiKey = ApiKey{"tfmclient"};
    cfg.options["minimumTagsWeight"] = ScraperOptionValue::makeInt(200);
    cfg.options["numberOfTags"] = ScraperOptionValue::makeInt(2);
    anidb.configure(cfg);

    tfm::media::Movie movie{};
    ASSERT_EQ(anidb.fetchMovie({"1", tfm::media::ExternalProvider::AniDb, true},
                               ScrapeOptions::withLanguage(LanguageCode::english()), movie),
              ScraperError::Ok);
    ASSERT_EQ(movie.genres.size(), 2U);
    EXPECT_EQ(movie.genres[0U], "cyberpunk");
    EXPECT_EQ(movie.genres[1U], "sci-fi");

    // numberOfTags == 0 suppresses all tags.
    cfg.options["numberOfTags"] = ScraperOptionValue::makeInt(0);
    anidb.configure(cfg);
    ASSERT_EQ(anidb.fetchMovie({"1", tfm::media::ExternalProvider::AniDb, true},
                               ScrapeOptions::withLanguage(LanguageCode::english()), movie),
              ScraperError::Ok);
    EXPECT_TRUE(movie.genres.empty());
}

TEST(ScraperProviderOptionsTest, TvdbPinMpdbCredsAndTraktClientId) {
    // TVDb: X-TVDB-Pin header added only when pin option is non-empty.
    {
        RecordingHttpClient http{};
        http.responseBody = R"({"data":[]})";
        TvdbScraper tvdb{http};

        ScraperConfig cfg{ScraperConfigStore::defaultsFor("tvdb", tvdb.configSchema())};
        cfg.apiKey = ApiKey{"tvdb-token"};
        tvdb.configure(cfg);

        ScraperQuery q{};
        q.title = "Dark";
        std::vector<SearchResult> results{};
        (void)tvdb.search(q, results);
        ASSERT_EQ(http.requests.size(), 1U);
        bool foundPin{false};
        for (const auto& h : http.requests[0U].headers) {
            if (h.first == "X-TVDB-Pin") {
                foundPin = true;
            }
        }
        EXPECT_FALSE(foundPin);

        cfg.options["pin"] = ScraperOptionValue::makeSecret("9988");
        tvdb.configure(cfg);
        (void)tvdb.search(q, results);
        ASSERT_EQ(http.requests.size(), 2U);
        for (const auto& h : http.requests[1U].headers) {
            if (h.first == "X-TVDB-Pin") {
                foundPin = (h.second == "9988");
            }
        }
        EXPECT_TRUE(foundPin);
    }

    // MPDB: username and aboKey appended when non-empty.
    {
        RecordingHttpClient http{};
        http.responseBody = R"({"movies":[]})";
        MpdbScraper mpdb{http};

        ScraperConfig cfg{ScraperConfigStore::defaultsFor("mpdb", mpdb.configSchema())};
        cfg.apiKey = ApiKey{"mpdb-key"};
        cfg.options["username"] = ScraperOptionValue::makeText("jean");
        cfg.options["aboKey"] = ScraperOptionValue::makeSecret("abo123");
        mpdb.configure(cfg);

        ScraperQuery q{};
        q.title = "Amelie";
        std::vector<SearchResult> results{};
        (void)mpdb.search(q, results);
        ASSERT_EQ(http.urls.size(), 1U);
        EXPECT_NE(http.urls[0U].find("&username=jean"), std::string::npos);
        EXPECT_NE(http.urls[0U].find("&abokey=abo123"), std::string::npos);
    }

    // Trakt: clientId option used when apiKey is empty; apiKey takes precedence.
    {
        RecordingHttpClient http{};
        http.responseBody = R"([])";
        TraktScraper trakt{http};

        ScraperConfig cfg{ScraperConfigStore::defaultsFor("trakt", trakt.configSchema())};
        cfg.options["clientId"] = ScraperOptionValue::makeSecret("opt-client");
        trakt.configure(cfg);

        ScraperQuery q{};
        q.title = "Arrival";
        std::vector<SearchResult> results{};
        (void)trakt.search(q, results);
        ASSERT_EQ(http.requests.size(), 1U);
        std::string sentKey{};
        for (const auto& h : http.requests[0U].headers) {
            if (h.first == "trakt-api-key") {
                sentKey = h.second;
            }
        }
        EXPECT_EQ(sentKey, "opt-client");

        cfg.apiKey = ApiKey{"primary-key"};
        trakt.configure(cfg);
        (void)trakt.search(q, results);
        ASSERT_EQ(http.requests.size(), 2U);
        sentKey.clear();
        for (const auto& h : http.requests[1U].headers) {
            if (h.first == "trakt-api-key") {
                sentKey = h.second;
            }
        }
        EXPECT_EQ(sentKey, "primary-key");
    }
}

TEST(ScraperFieldMaskTest, RespectsMaskAndOverwriteModes) {
    ScrapeFieldMask mask{ScrapeFieldMask::none()};
    EXPECT_FALSE(mask.anySelected());
    EXPECT_EQ(mask.selectedCount(), 0U);
    EXPECT_FALSE(mask.setByKey("nonexistent_key", true));
    EXPECT_FALSE(mask.getByKey("nonexistent_key"));

    EXPECT_TRUE(mask.setByKey("title", true));
    EXPECT_TRUE(mask.setByKey("plot", true));
    EXPECT_TRUE(mask.anySelected());
    EXPECT_EQ(mask.selectedCount(), 2U);
    EXPECT_TRUE(mask.getByKey("title"));
    EXPECT_FALSE(mask.getByKey("tagline"));

    tfm::media::Movie target{};
    target.title = "Existing Title";
    target.plot.clear();

    tfm::media::Movie scraped{};
    scraped.title = "Scraped Title";
    scraped.plot = "Scraped Plot";
    scraped.tagline = "Scraped Tagline";

    const MergeReport fillReport{
        MetadataMerge::mergeMovie(target, scraped, mask, OverwriteMode::FillEmptyOnly)};
    EXPECT_EQ(target.title, "Existing Title");
    EXPECT_EQ(target.plot, "Scraped Plot");
    EXPECT_TRUE(target.tagline.empty());
    EXPECT_EQ(fillReport.fieldsUpdated, 1U);
    EXPECT_EQ(fillReport.fieldsPreserved, 1U);

    const MergeReport overwriteReport{
        MetadataMerge::mergeMovie(target, scraped, mask, OverwriteMode::OverwriteAll)};
    EXPECT_EQ(target.title, "Scraped Title");
    EXPECT_TRUE(target.tagline.empty());
    EXPECT_GE(overwriteReport.fieldsUpdated, 1U);
}

TEST(ScraperOptionsTest, DefaultsWithLanguageAndSubtitleQueryPropagation) {
    const ScrapeOptions def{};
    EXPECT_EQ(def.language.view(), "en");
    EXPECT_EQ(def.certificationCountry, "US");
    EXPECT_TRUE(def.releaseDateCountry.empty());
    EXPECT_EQ(def.fieldMask, 0x7FFFFFFFULL);

    const auto deLang{LanguageCode::create("de")};
    ASSERT_TRUE(deLang.has_value());
    const ScrapeOptions deOpts{ScrapeOptions::withLanguage(*deLang)};
    EXPECT_EQ(deOpts.language.view(), "de");
    EXPECT_EQ(deOpts.certificationCountry, "US");

    // Verify ISubtitleScraper::searchByQuery forwards query.languages[0] into ScraperQuery::options.language.
    class CapturingSubProvider final : public ISubtitleScraper {
    public:
        CapturingSubProvider() : id_{*ScraperId::create("capsub")} {}
        [[nodiscard]] const ScraperId& id() const noexcept override { return id_; }
        [[nodiscard]] std::string_view displayName() const noexcept override { return "CapSub"; }
        [[nodiscard]] ScraperCaps capabilities() const noexcept override {
            ScraperCaps c{};
            c.subtitles = true;
            return c;
        }
        [[nodiscard]] std::vector<ScraperOptionDef> configSchema() const override { return {}; }
        void configure(const ScraperConfig&) override {}
        [[nodiscard]] ScraperError searchSubtitles(const ScraperQuery& q,
                                                   std::vector<SubtitleResult>&) override {
            capturedLang = std::string{q.options.language.view()};
            return ScraperError::Ok;
        }
        [[nodiscard]] ScraperError downloadSubtitle(const SubtitleResult&,
                                                    std::string&,
                                                    SubtitleQuotaInfo*) override {
            return ScraperError::NotSupported;
        }
        std::string capturedLang{};
    private:
        ScraperId id_;
    };

    CapturingSubProvider sub{};
    SubtitleQuery sq{};
    sq.title = "Inception";
    sq.languages = {*deLang};
    std::vector<SubtitleResult> out{};
    EXPECT_EQ(sub.searchByQuery(sq, out), ScraperError::Ok);
    EXPECT_EQ(sub.capturedLang, "de");

    // Empty languages list keeps default english in ScraperQuery::options.language.
    sq.languages.clear();
    EXPECT_EQ(sub.searchByQuery(sq, out), ScraperError::Ok);
    EXPECT_EQ(sub.capturedLang, "en");
}

TEST(ScraperOptionsTest, TmdbFetchMovieAppliesValidatedRegionAndDistinctCacheKeys) {
    RecordingHttpClient http{};
    http.responseBody = R"({"id":603,"title":"The Matrix","release_date":"1999-03-31"})";
    RateLimiter limiter{};
    ResponseCache cache{};
    TmdbScraper tmdb{http, &limiter, &cache};

    ScraperConfig cfg{ScraperConfigStore::defaultsFor("tmdb", tmdb.configSchema())};
    cfg.apiKey = ApiKey{"test-key"};
    tmdb.configure(cfg);

    const tfm::media::ExternalId id{"603", tfm::media::ExternalProvider::Tmdb, true};
    tfm::media::Movie mov{};

    ScrapeOptions deOpts{};
    deOpts.releaseDateCountry = "de";
    ASSERT_EQ(tmdb.fetchMovie(id, deOpts, mov), ScraperError::Ok);
    ASSERT_EQ(http.requests.size(), 1U);
    EXPECT_NE(http.requests[0U].url.find("&region=DE"), std::string::npos);

    // Distinct region ("US") must miss the "DE" cache entry and send region=US.
    ScrapeOptions usOpts{};
    usOpts.releaseDateCountry = "US";
    ASSERT_EQ(tmdb.fetchMovie(id, usOpts, mov), ScraperError::Ok);
    ASSERT_EQ(http.requests.size(), 2U);
    EXPECT_NE(http.requests[1U].url.find("&region=US"), std::string::npos);

    // Invalid region code is ignored cleanly (no query injection).
    ScrapeOptions badOpts{};
    badOpts.releaseDateCountry = "US&evil=1";
    ASSERT_EQ(tmdb.fetchMovie(id, badOpts, mov), ScraperError::Ok);
    ASSERT_EQ(http.requests.size(), 3U);
    EXPECT_EQ(http.requests[2U].url.find("region="), std::string::npos);
    EXPECT_EQ(http.requests[2U].url.find("evil="), std::string::npos);
}

} // namespace
} // namespace tfm::scraper
