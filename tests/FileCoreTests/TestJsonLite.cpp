/// @file TestJsonLite.cpp
/// @brief Unit, Unicode, depth-bound, and malformed-input MC/DC tests for JsonLite.

#include <clocale>
#include <cstddef>
#include <cstdint>

#include <limits>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "JsonLite.h"

namespace {

TEST(JsonLiteTests, ParsesNestedObjectsArraysAndUnicodeEscapes) {
    const std::string payload{
        R"({"title":"Caf\u00e9","year":1999,"rating":8.7,"ok":true,"empty":null,"tags":["sci-fi","action"]})"};
    tfm::file::JsonValue root{};
    ASSERT_EQ(tfm::file::JsonLite::parse(payload, root), tfm::file::JsonError::Ok);
    ASSERT_TRUE(root.isObject());
    EXPECT_EQ(root.getString("title"), "Caf\xC3\xA9");
    EXPECT_EQ(root.getInt64("year"), 1999);
    EXPECT_NEAR(root.getNumber("rating"), 8.7, 0.001);
    ASSERT_NE(root.find("ok"), nullptr);
    EXPECT_TRUE(root.find("ok")->boolVal);
    ASSERT_NE(root.find("tags"), nullptr);
    ASSERT_EQ(root.find("tags")->arrayVal.size(), 2U);
}

TEST(JsonLiteTests, RejectsExcessiveDepthAndMalformedSyntax) {
    // 40 nested arrays (> kMaxDepth = 32) must trigger DepthLimitExceeded.
    const std::string deep{std::string(40U, '[') + std::string(40U, ']')};
    tfm::file::JsonValue out{};
    EXPECT_EQ(tfm::file::JsonLite::parse(deep, out), tfm::file::JsonError::DepthLimitExceeded);

    // Custom stricter maxDepth (e.g., 16 for configs) rejects 17-deep and accepts 16-deep.
    const std::string d16{std::string(16U, '[') + std::string(16U, ']')};
    const std::string d17{std::string(17U, '[') + std::string(17U, ']')};
    EXPECT_EQ(tfm::file::JsonLite::parse(d16, out, 16U), tfm::file::JsonError::Ok);
    EXPECT_EQ(tfm::file::JsonLite::parse(d17, out, 16U), tfm::file::JsonError::DepthLimitExceeded);

    EXPECT_EQ(tfm::file::JsonLite::parse("", out), tfm::file::JsonError::EmptyInput);
    EXPECT_EQ(tfm::file::JsonLite::parse("{\"a\":1} trailing", out),
              tfm::file::JsonError::MalformedSyntax);
    EXPECT_EQ(tfm::file::JsonLite::parse("{\"unterminated", out),
              tfm::file::JsonError::MalformedSyntax);
    EXPECT_EQ(tfm::file::JsonLite::parse("[1, 2,]", out),
              tfm::file::JsonError::MalformedSyntax);
}

TEST(JsonLiteTests, HandlesSurrogatePairsScientificNotationAndControlChars) {
    const std::string payload{
        R"({"emoji":"\uD83D\uDE00","sci":1.5e-2,"neg":-2.5E+3})"};
    tfm::file::JsonValue root{};
    ASSERT_EQ(tfm::file::JsonLite::parse(payload, root), tfm::file::JsonError::Ok);
    EXPECT_EQ(root.getString("emoji"), "\xF0\x9F\x98\x80");
    EXPECT_NEAR(root.getNumber("sci"), 0.015, 0.0001);
    EXPECT_NEAR(root.getNumber("neg"), -2500.0, 0.001);

    // Unescaped control char (< 0x20) and bad \u hex must fail with MalformedSyntax.
    tfm::file::JsonValue bad{};
    EXPECT_EQ(tfm::file::JsonLite::parse("{\"k\":\"a\nb\"}", bad),
              tfm::file::JsonError::MalformedSyntax);
    EXPECT_EQ(tfm::file::JsonLite::parse("{\"k\":\"\\u12ZZ\"}", bad),
              tfm::file::JsonError::MalformedSyntax);
    EXPECT_EQ(tfm::file::JsonLite::parse("{\"k\":\"\\uD83D\"}", bad),
              tfm::file::JsonError::Ok);
}

TEST(JsonLiteTests, StrictNumericAndBoolHelpersRejectInvalidValues) {
    const std::string payload{
        R"({"ok":true,"off":false,"u32max":4294967295,"u32over":4294967296,"neg":-42,"frac":3.5,"str":"123","huge":1e25})"};
    tfm::file::JsonValue root{};
    ASSERT_EQ(tfm::file::JsonLite::parse(payload, root), tfm::file::JsonError::Ok);

    EXPECT_TRUE(root.getBool("ok", false));
    EXPECT_FALSE(root.getBool("off", true));
    EXPECT_TRUE(root.getBool("missing", true));
    EXPECT_FALSE(root.getBool("str", false));

    std::uint32_t u32{0U};
    EXPECT_TRUE(root.find("u32max")->readUint32(u32));
    EXPECT_EQ(u32, 4294967295U);
    EXPECT_FALSE(root.find("u32over")->readUint32(u32));
    EXPECT_FALSE(root.find("neg")->readUint32(u32));
    EXPECT_FALSE(root.find("frac")->readUint32(u32));
    EXPECT_FALSE(root.find("str")->readUint32(u32));

    std::uint64_t u64{0U};
    EXPECT_TRUE(root.find("u32over")->readUint64(u64));
    EXPECT_EQ(u64, 4294967296ULL);
    EXPECT_FALSE(root.find("neg")->readUint64(u64));
    EXPECT_FALSE(root.find("huge")->readUint64(u64));
    EXPECT_FALSE(root.find("frac")->readUint64(u64));

    std::int64_t i64{0};
    EXPECT_TRUE(root.find("neg")->readInt64(i64));
    EXPECT_EQ(i64, -42);
    EXPECT_FALSE(root.find("huge")->readInt64(i64));
    EXPECT_FALSE(root.find("frac")->readInt64(i64));
    EXPECT_FALSE(root.find("str")->readInt64(i64));
}

TEST(JsonLiteTests, CoversEveryTypePredicateAndAccessorOnWrongTypes) {
    const std::string payload{
        R"({"obj":{},"arr":[],"str":"hi","num":42.5,"neg":-7,"flag":true,"nil":null})"};
    tfm::file::JsonValue root{};
    ASSERT_EQ(tfm::file::JsonLite::parse(payload, root), tfm::file::JsonError::Ok);

    // Every is*() predicate tested true and false.
    EXPECT_TRUE(root.isObject());
    EXPECT_FALSE(root.isArray());
    EXPECT_FALSE(root.isString());
    EXPECT_FALSE(root.isNumber());
    EXPECT_FALSE(root.isBool());

    const tfm::file::JsonValue* const obj{root.find("obj")};
    const tfm::file::JsonValue* const arr{root.find("arr")};
    const tfm::file::JsonValue* const str{root.find("str")};
    const tfm::file::JsonValue* const num{root.find("num")};
    const tfm::file::JsonValue* const flag{root.find("flag")};
    const tfm::file::JsonValue* const nil{root.find("nil")};
    ASSERT_NE(obj, nullptr);
    ASSERT_NE(arr, nullptr);
    ASSERT_NE(str, nullptr);
    ASSERT_NE(num, nullptr);
    ASSERT_NE(flag, nullptr);
    ASSERT_NE(nil, nullptr);

    EXPECT_TRUE(obj->isObject());
    EXPECT_TRUE(arr->isArray());
    EXPECT_TRUE(str->isString());
    EXPECT_TRUE(num->isNumber());
    EXPECT_TRUE(flag->isBool());
    EXPECT_FALSE(nil->isObject());
    EXPECT_FALSE(nil->isArray());
    EXPECT_FALSE(nil->isString());
    EXPECT_FALSE(nil->isNumber());
    EXPECT_FALSE(nil->isBool());

    // find() on non-object and missing key returns nullptr.
    EXPECT_EQ(arr->find("obj"), nullptr);
    EXPECT_EQ(str->find("obj"), nullptr);
    EXPECT_EQ(root.find("missing"), nullptr);

    // Accessors return empty / fallback on wrong type, missing key, or non-object receiver.
    EXPECT_TRUE(root.getString("num").empty());
    EXPECT_TRUE(root.getString("missing").empty());
    EXPECT_TRUE(arr->getString("str").empty());

    EXPECT_DOUBLE_EQ(root.getNumber("num", -1.0), 42.5);
    EXPECT_DOUBLE_EQ(root.getNumber("str", -1.0), -1.0);
    EXPECT_DOUBLE_EQ(root.getNumber("missing", 9.5), 9.5);
    EXPECT_DOUBLE_EQ(arr->getNumber("num", 3.5), 3.5);

    EXPECT_EQ(root.getInt64("neg", 99), -7);
    EXPECT_EQ(root.getInt64("str", 99), 99);
    EXPECT_EQ(root.getInt64("missing", 77), 77);
    EXPECT_EQ(arr->getInt64("neg", 55), 55);

    EXPECT_TRUE(root.getBool("flag", false));
    EXPECT_FALSE(root.getBool("missing", false));
    EXPECT_TRUE(arr->getBool("flag", true));
}

TEST(JsonLiteTests, CoversAllEscapesUtf8LengthsAndParserErrorBranches) {
    // 1/2/3/4-byte UTF-8 via \u plus all standard escape sequences.
    const std::string escPayload{
        R"({"esc":"\"\\/\b\f\n\r\t","u1":"\u0041","u2":"\u00E9","u3":"\u20AC","u4":"\uD83D\uDE00"})"};
    tfm::file::JsonValue root{};
    ASSERT_EQ(tfm::file::JsonLite::parse(escPayload, root), tfm::file::JsonError::Ok);
    EXPECT_EQ(root.getString("esc"), "\"\\/\b\f\n\r\t");
    EXPECT_EQ(root.getString("u1"), "A");
    EXPECT_EQ(root.getString("u2"), "\xC3\xA9");
    EXPECT_EQ(root.getString("u3"), "\xE2\x82\xAC");
    EXPECT_EQ(root.getString("u4"), "\xF0\x9F\x98\x80");

    // PayloadTooLarge and whitespace-only EmptyInput.
    tfm::file::JsonValue out{};
    out.kind = tfm::file::JsonKind::Bool;
    out.boolVal = true;
    EXPECT_EQ(tfm::file::JsonLite::parse("   \t\r\n  ", out), tfm::file::JsonError::EmptyInput);
    EXPECT_FALSE(out.isBool()); // outValue reset before returning error.

    const std::string tooBig(tfm::file::JsonLite::kMaxPayloadBytes + 1U, ' ');
    EXPECT_EQ(tfm::file::JsonLite::parse(tooBig, out), tfm::file::JsonError::PayloadTooLarge);

    // maxDepth == 0 and maxDepth > kMaxDepth clamp back to kMaxDepth (32).
    const std::string d32{std::string(32U, '[') + std::string(32U, ']')};
    const std::string d33{std::string(33U, '[') + std::string(33U, ']')};
    EXPECT_EQ(tfm::file::JsonLite::parse(d32, out, 0U), tfm::file::JsonError::Ok);
    EXPECT_EQ(tfm::file::JsonLite::parse(d33, out, 0U), tfm::file::JsonError::DepthLimitExceeded);
    EXPECT_EQ(tfm::file::JsonLite::parse(d32, out, 99U), tfm::file::JsonError::Ok);
    EXPECT_EQ(tfm::file::JsonLite::parse(d33, out, 99U), tfm::file::JsonError::DepthLimitExceeded);

    // Malformed syntax branches: escapes, surrogates, numbers, literals, delimiters.
    const char* const kMalformed[]{
        R"({"a":"\x"})",
        R"({"a":"\uD83D\u0041"})",
        R"({"a":"unterminated\)",
        R"({"a":01})",
        R"({"a":1.})",
        R"({"a":1e})",
        R"({"a":-})",
        R"({"a":1e999})",
        R"({"a":tru})",
        R"({"a":fals})",
        R"({"a":nul})",
        R"({"a" 1})",
        R"({"a":1,})",
        R"({"a":1)",
        R"({"a":)",
        R"({)",
        R"([)",
        R"([1 2])",
        R"([1)",
        R"(?)",
    };
    for (const char* const sample : kMalformed) {
        EXPECT_EQ(tfm::file::JsonLite::parse(sample, out), tfm::file::JsonError::MalformedSyntax)
            << "Expected MalformedSyntax for: " << sample;
    }

    // Read bounds exact zero and negative-zero.
    ASSERT_EQ(tfm::file::JsonLite::parse(R"({"z":0,"nz":-0.0})", out), tfm::file::JsonError::Ok);
    std::uint64_t u64{99U};
    std::uint32_t u32{99U};
    std::int64_t i64{99};
    EXPECT_TRUE(out.find("z")->readUint64(u64));
    EXPECT_EQ(u64, 0U);
    EXPECT_TRUE(out.find("z")->readUint32(u32));
    EXPECT_EQ(u32, 0U);
    EXPECT_TRUE(out.find("z")->readInt64(i64));
    EXPECT_EQ(i64, 0);
    EXPECT_TRUE(out.find("nz")->readInt64(i64));
    EXPECT_EQ(i64, 0);
}

TEST(JsonLiteTests, OptionalFieldReadersAndTypeMismatchRejection) {
    const std::string payload{
        R"({"s":"ok","b":true,"u32":42,"u64":5000000000,"i64":-99,"arr":["a","b"],"bad":[1,"x"],"n":123})"};
    tfm::file::JsonValue root{};
    ASSERT_EQ(tfm::file::JsonLite::parse(payload, root), tfm::file::JsonError::Ok);

    // Absent keys leave destination untouched and return true.
    std::string s{"keep"};
    bool b{true};
    std::uint32_t u32{7U};
    std::uint64_t u64{8U};
    std::int64_t i64{-9};
    std::vector<std::string> arr{"keep"};
    EXPECT_TRUE(root.readStr("missing", s));
    EXPECT_EQ(s, "keep");
    EXPECT_TRUE(root.readBool("missing", b));
    EXPECT_TRUE(b);
    EXPECT_TRUE(root.readU32("missing", u32));
    EXPECT_EQ(u32, 7U);
    EXPECT_TRUE(root.readU64("missing", u64));
    EXPECT_EQ(u64, 8U);
    EXPECT_TRUE(root.readI64("missing", i64));
    EXPECT_EQ(i64, -9);
    EXPECT_TRUE(root.readStrArr("missing", arr));
    ASSERT_EQ(arr.size(), 1U);

    // Present valid keys populate destination.
    EXPECT_TRUE(root.readStr("s", s));
    EXPECT_EQ(s, "ok");
    EXPECT_TRUE(root.readBool("b", b));
    EXPECT_TRUE(b);
    EXPECT_TRUE(root.readU32("u32", u32));
    EXPECT_EQ(u32, 42U);
    EXPECT_TRUE(root.readU64("u64", u64));
    EXPECT_EQ(u64, 5000000000ULL);
    EXPECT_TRUE(root.readI64("i64", i64));
    EXPECT_EQ(i64, -99);
    EXPECT_TRUE(root.readStrArr("arr", arr));
    ASSERT_EQ(arr.size(), 2U);
    EXPECT_EQ(arr[0], "a");
    EXPECT_EQ(arr[1], "b");

    // Wrong types, overflow, and maxItems cap return false.
    EXPECT_FALSE(root.readStr("n", s));
    EXPECT_FALSE(root.readBool("n", b));
    EXPECT_FALSE(root.readU32("u64", u32));
    EXPECT_FALSE(root.readU64("i64", u64));
    EXPECT_FALSE(root.readI64("s", i64));
    EXPECT_FALSE(root.readStrArr("bad", arr));
    EXPECT_FALSE(root.readStrArr("arr", arr, 1U));
    EXPECT_FALSE(root.readStrArr("s", arr));
}

TEST(JsonLiteTests, ExactIeee754BoundsNonObjectReceiversAndTruncatedUnicode) {
    // Exact 2^64 / -2^63 / 2^63 boundaries and non-number readUint64.
    const std::string payload{
        R"({"u64Edge":18446744073709551616,"i64Min":-9223372036854775808,"i64Edge":9223372036854775808,"s":"x","arr":[1]})"};
    tfm::file::JsonValue root{};
    ASSERT_EQ(tfm::file::JsonLite::parse(payload, root), tfm::file::JsonError::Ok);

    std::uint64_t u64{0U};
    std::int64_t i64{0};
    EXPECT_FALSE(root.find("u64Edge")->readUint64(u64));
    EXPECT_FALSE(root.find("s")->readUint64(u64));
    EXPECT_TRUE(root.find("i64Min")->readInt64(i64));
    EXPECT_EQ(i64, std::numeric_limits<std::int64_t>::min());
    EXPECT_FALSE(root.find("i64Edge")->readInt64(i64));

    // Optional field readers on non-object receiver treat key as absent (no-op true).
    const tfm::file::JsonValue* const nonObj{root.find("arr")};
    ASSERT_NE(nonObj, nullptr);
    std::string s{"keep"};
    bool b{true};
    std::uint32_t u32{7U};
    std::vector<std::string> vec{"keep"};
    EXPECT_TRUE(nonObj->readStr("k", s));
    EXPECT_TRUE(nonObj->readBool("k", b));
    EXPECT_TRUE(nonObj->readU32("k", u32));
    EXPECT_TRUE(nonObj->readU64("k", u64));
    EXPECT_TRUE(nonObj->readI64("k", i64));
    EXPECT_TRUE(nonObj->readStrArr("k", vec));
    EXPECT_EQ(s, "keep");
    EXPECT_TRUE(b);
    EXPECT_EQ(u32, 7U);
    ASSERT_EQ(vec.size(), 1U);

    // Truncated \u escape and maxDepth == 1 edge.
    tfm::file::JsonValue out{};
    EXPECT_EQ(tfm::file::JsonLite::parse(R"({"a":"\u12"})", out),
              tfm::file::JsonError::MalformedSyntax);
    EXPECT_EQ(tfm::file::JsonLite::parse("[]", out, 1U), tfm::file::JsonError::Ok);
    EXPECT_EQ(tfm::file::JsonLite::parse("[[]]", out, 1U),
              tfm::file::JsonError::DepthLimitExceeded);
}

TEST(JsonLiteTests, DuplicateKeysAndSpecialKeyLookup) {
    // RFC 8259 allows duplicate keys; lock deterministic std::map behavior.
    const std::string payload{
        "{\"a\":1,\"a\":2,\"\":10,\"a\\nb\\\"c\":20,\"\\u00e9\":30}"};
    tfm::file::JsonValue root{};
    ASSERT_EQ(tfm::file::JsonLite::parse(payload, root), tfm::file::JsonError::Ok);
    ASSERT_TRUE(root.isObject());
    ASSERT_NE(root.find("a"), nullptr);
    // RFC 8259 allows duplicate keys; JsonLite uses last-value-wins.
    EXPECT_EQ(root.getInt64("a"), 2);
    EXPECT_EQ(root.getInt64(""), 10);
    EXPECT_EQ(root.getInt64("a\nb\"c"), 20);
    EXPECT_EQ(root.getInt64("\xC3\xA9"), 30);
}

TEST(JsonLiteTests, RejectsBomNonJsonWsAndAllControlChars) {
    tfm::file::JsonValue out{};
    EXPECT_EQ(tfm::file::JsonLite::parse("\xEF\xBB\xBF{}", out),
              tfm::file::JsonError::MalformedSyntax);
    EXPECT_EQ(tfm::file::JsonLite::parse("\f{}", out),
              tfm::file::JsonError::MalformedSyntax);
    EXPECT_EQ(tfm::file::JsonLite::parse("\v{}", out),
              tfm::file::JsonError::MalformedSyntax);
    EXPECT_EQ(tfm::file::JsonLite::parse("\xC2\xA0{}", out),
              tfm::file::JsonError::MalformedSyntax);

    // Every unescaped control byte 0x00..0x1F inside a string must be rejected.
    for (std::uint32_t byte{0U}; byte < 0x20U; ++byte) {
        std::string sample{"{\"k\":\"a"};
        sample.push_back(static_cast<char>(byte));
        sample.append("b\"}");
        EXPECT_EQ(tfm::file::JsonLite::parse(sample, out),
                  tfm::file::JsonError::MalformedSyntax)
            << "Control byte: " << byte;
    }
}

TEST(JsonLiteTests, EscapedNullAndSurrogatePairEdges) {
    tfm::file::JsonValue out{};
    // Escaped \u0000 is parsed without rejecting; lock current output behavior.
    EXPECT_EQ(tfm::file::JsonLite::parse("{\"k\":\"\\u0000\"}", out), tfm::file::JsonError::Ok);
    // Lone low surrogate and malformed surrogate pairs.
    EXPECT_EQ(tfm::file::JsonLite::parse("{\"k\":\"\\uDC00\"}", out), tfm::file::JsonError::Ok);
    EXPECT_EQ(tfm::file::JsonLite::parse("{\"k\":\"\\uDC00\\uD800\"}", out),
              tfm::file::JsonError::Ok);
    // Two consecutive high surrogates are rejected as MalformedSyntax.
    EXPECT_EQ(tfm::file::JsonLite::parse("{\"k\":\"\\uD83D\\uD83D\"}", out),
              tfm::file::JsonError::MalformedSyntax);
    // Truncated second surrogate fails syntax check.
    EXPECT_EQ(tfm::file::JsonLite::parse("{\"k\":\"\\uD83D\\uDE\"}", out),
              tfm::file::JsonError::MalformedSyntax);
}

TEST(JsonLiteTests, RejectsNonStandardSyntaxAndMultiRoot) {
    const char* const kInvalid[]{
        "/* comment */ {}",
        "// comment\n{}",
        "'single'",
        "{a:1}",
        "NaN",
        "Infinity",
        "-Infinity",
        "+1",
        ".5",
        "0x1",
        "1e+",
        "1e-",
        "1 2",
        "{} {}",
        "truefalse",
    };

    tfm::file::JsonValue out{};
    for (const char* const sample : kInvalid) {
        EXPECT_EQ(tfm::file::JsonLite::parse(sample, out),
                  tfm::file::JsonError::MalformedSyntax)
            << "Input: " << sample;
    }
}

TEST(JsonLiteTests, AllowsScalarRootsAndChecksObjectDepth) {
    tfm::file::JsonValue out{};

    ASSERT_EQ(tfm::file::JsonLite::parse("true", out), tfm::file::JsonError::Ok);
    EXPECT_TRUE(out.isBool());
    EXPECT_TRUE(out.boolVal);

    ASSERT_EQ(tfm::file::JsonLite::parse("false", out), tfm::file::JsonError::Ok);
    EXPECT_TRUE(out.isBool());
    EXPECT_FALSE(out.boolVal);

    ASSERT_EQ(tfm::file::JsonLite::parse("null", out), tfm::file::JsonError::Ok);
    EXPECT_EQ(out.kind, tfm::file::JsonKind::Null);

    ASSERT_EQ(tfm::file::JsonLite::parse("42", out), tfm::file::JsonError::Ok);
    EXPECT_TRUE(out.isNumber());
    EXPECT_DOUBLE_EQ(out.numberVal, 42.0);

    ASSERT_EQ(tfm::file::JsonLite::parse("\"str\"", out), tfm::file::JsonError::Ok);
    EXPECT_TRUE(out.isString());
    EXPECT_EQ(out.stringVal, "str");

    auto buildObjDepth = [](std::size_t depth) {
        std::string s{};
        for (std::size_t i{0U}; i < depth; ++i) {
            s.append("{\"a\":");
        }
        s.append("1");
        s.append(depth, '}');
        return s;
    };

    // Leaf value inside kMaxDepth-1 objects is at depth kMaxDepth (Ok); kMaxDepth objects fails.
    EXPECT_EQ(tfm::file::JsonLite::parse(buildObjDepth(tfm::file::JsonLite::kMaxDepth - 1U), out),
              tfm::file::JsonError::Ok);
    EXPECT_EQ(tfm::file::JsonLite::parse(buildObjDepth(tfm::file::JsonLite::kMaxDepth), out),
              tfm::file::JsonError::DepthLimitExceeded);
}

TEST(JsonLiteTests, HandlesNumberUnderflowAndNegativeZero) {
    tfm::file::JsonValue out{};
    EXPECT_EQ(tfm::file::JsonLite::parse(R"({"nz":-0,"nze":-0.0e0})", out),
              tfm::file::JsonError::Ok);
    ASSERT_TRUE(out.isObject());
    EXPECT_DOUBLE_EQ(out.getNumber("nz", 1.0), 0.0);
    EXPECT_DOUBLE_EQ(out.getNumber("nze", 1.0), 0.0);

    // Subnormal underflow (1e-400) and overflow (1e309) both fail with MalformedSyntax.
    EXPECT_EQ(tfm::file::JsonLite::parse("1e-400", out),
              tfm::file::JsonError::MalformedSyntax);
    EXPECT_EQ(tfm::file::JsonLite::parse("1e309", out),
              tfm::file::JsonError::MalformedSyntax);
}

TEST(JsonLiteTests, ParsesFloatsUnderCommaDecimalLocale) {
    const char* const prevRaw{std::setlocale(LC_NUMERIC, nullptr)};
    const std::string prevLocale{(prevRaw != nullptr) ? prevRaw : "C"};
    struct LocaleRestore final {
        std::string saved;
        ~LocaleRestore() { static_cast<void>(std::setlocale(LC_NUMERIC, saved.c_str())); }
    } restore{prevLocale};

    const char* selected{nullptr};
    for (const char* const cand : {"el_GR.UTF-8", "de_DE.UTF-8", "fr_FR.UTF-8"}) {
        if (std::setlocale(LC_NUMERIC, cand) != nullptr) {
            const std::lconv* const lc{std::localeconv()};
            if ((lc != nullptr) && (lc->decimal_point != nullptr) &&
                (lc->decimal_point[0] == ',')) {
                selected = cand;
                break;
            }
        }
    }
    if (selected == nullptr) {
        GTEST_SKIP() << "No comma-decimal locale installed on this host";
    }

    tfm::file::JsonValue out{};
    ASSERT_EQ(tfm::file::JsonLite::parse(R"({"score":0.75,"neg":-12.34,"sci":1.5e2})", out),
              tfm::file::JsonError::Ok);
    ASSERT_TRUE(out.isObject());
    EXPECT_DOUBLE_EQ(out.getNumber("score", -1.0), 0.75);
    EXPECT_DOUBLE_EQ(out.getNumber("neg", 0.0), -12.34);
    EXPECT_DOUBLE_EQ(out.getNumber("sci", 0.0), 150.0);

    // Underflow still fails cleanly under comma-decimal locale.
    EXPECT_EQ(tfm::file::JsonLite::parse("1e-400", out),
              tfm::file::JsonError::MalformedSyntax);
}

} // namespace
