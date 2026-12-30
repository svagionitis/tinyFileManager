/// @file TestXmlLite.cpp
/// @brief Unit tests covering every XmlNode and XmlLite method and edge case.

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>

#include <gtest/gtest.h>

#include "XmlLite.h"

namespace tfm::media::test {

namespace {

std::string buildNestedXml(std::size_t depth) {
    std::string xml{};
    xml.reserve(depth * 7U);
    for (std::size_t i{0U}; i < depth; ++i) {
        xml.append("<a>");
    }
    for (std::size_t i{0U}; i < depth; ++i) {
        xml.append("</a>");
    }
    return xml;
}

} // namespace

TEST(XmlLiteTest, NodeAttrAndFindChildEdgeCases) {
    XmlNode node{};
    node.tag = "movie";
    EXPECT_TRUE(node.attr("id").empty());
    EXPECT_EQ(node.findChild("title"), nullptr);

    node.attrs.emplace_back("id", "42");
    node.attrs.emplace_back("id", "99");
    node.attrs.emplace_back("empty", "");

    EXPECT_EQ(node.attr("id"), "42");
    EXPECT_TRUE(node.attr("ID").empty());
    EXPECT_TRUE(node.attr("missing").empty());
    EXPECT_TRUE(node.attr("empty").empty());

    XmlNode c1{};
    c1.tag = "title";
    c1.text = "First";
    XmlNode c2{};
    c2.tag = "title";
    c2.text = "Second";
    node.children.push_back(c1);
    node.children.push_back(c2);

    const XmlNode* found{node.findChild("title")};
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(found->text, "First");
    EXPECT_EQ(node.findChild("Title"), nullptr);
    EXPECT_EQ(node.findChild("year"), nullptr);
}

TEST(XmlLiteTest, EscapeXmlCoversAllSpecialCharsAndPassthrough) {
    EXPECT_EQ(XmlLite::escapeXml(""), "");
    EXPECT_EQ(XmlLite::escapeXml("plain ASCII 123"), "plain ASCII 123");
    EXPECT_EQ(XmlLite::escapeXml("caf\xC3\xA9"), "caf\xC3\xA9");
    EXPECT_EQ(XmlLite::escapeXml("&<>\"'"), "&amp;&lt;&gt;&quot;&apos;");
    EXPECT_EQ(XmlLite::escapeXml("&amp;"), "&amp;amp;");
}

TEST(XmlLiteTest, UnescapeXmlNamedAndNumericUtf8References) {
    EXPECT_EQ(XmlLite::unescapeXml(""), "");
    EXPECT_EQ(XmlLite::unescapeXml("hello"), "hello");
    EXPECT_EQ(XmlLite::unescapeXml("&amp;&lt;&gt;&quot;&apos;"), "&<>\"'");
    EXPECT_EQ(XmlLite::unescapeXml("&amp;lt;"), "&lt;");

    // 1-byte, 2-byte, 3-byte, and 4-byte UTF-8 decimal numeric refs.
    EXPECT_EQ(XmlLite::unescapeXml("&#65;"), "A");
    EXPECT_EQ(XmlLite::unescapeXml("&#127;"), std::string(1U, '\x7F'));
    EXPECT_EQ(XmlLite::unescapeXml("&#233;"), "\xC3\xA9");
    EXPECT_EQ(XmlLite::unescapeXml("&#8364;"), "\xE2\x82\xAC");
    EXPECT_EQ(XmlLite::unescapeXml("&#128512;"), "\xF0\x9F\x98\x80");
    EXPECT_EQ(XmlLite::unescapeXml("&#1114111;"), "\xF4\x8F\xBF\xBF");

    // Hex numeric refs with lowercase/uppercase prefixes and digits.
    EXPECT_EQ(XmlLite::unescapeXml("&#x41;&#X62;&#x00e9;&#X20AC;&#x1f600;"),
              "Ab\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");

    // Zero and out-of-range Unicode scalar values are dropped.
    EXPECT_EQ(XmlLite::unescapeXml("a&#0;b&#x0;c&#1114112;d&#x110000;e"), "abcde");
}

TEST(XmlLiteTest, UnescapeXmlMalformedAndOverlongReferences) {
    // Unknown or invalid references are preserved verbatim.
    EXPECT_EQ(XmlLite::unescapeXml("&unknown;"), "&unknown;");
    EXPECT_EQ(XmlLite::unescapeXml("&#;"), "&#;");
    EXPECT_EQ(XmlLite::unescapeXml("&#x;"), "&#x;");
    EXPECT_EQ(XmlLite::unescapeXml("&#X;"), "&#X;");
    EXPECT_EQ(XmlLite::unescapeXml("&#12a;"), "&#12a;");
    EXPECT_EQ(XmlLite::unescapeXml("&#x12g;"), "&#x12g;");

    // Missing semicolon or semicolon further than 12 bytes emits literal '&'.
    EXPECT_EQ(XmlLite::unescapeXml("&amp"), "&amp");
    EXPECT_EQ(XmlLite::unescapeXml("&abcdefghijkl;"), "&abcdefghijkl;");
    // Current scanner pairs first '&' with the next ';' within 12 bytes ("y&lt").
    EXPECT_EQ(XmlLite::unescapeXml("x&y&lt;z"), "x&y&lt;z");
    // Beyond 12 bytes, the literal '&' is emitted and the later entity still decodes.
    EXPECT_EQ(XmlLite::unescapeXml("x&1234567890&lt;z"), "x&1234567890<z");
}

TEST(XmlLiteTest, ParseValidDocumentsBomPrologCdataAndAttributes) {
    const std::string xml{
        "\xEF\xBB\xBF"
        "  <?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "  <!-- prolog comment -->\n"
        "  <?pi target?>\n"
        "<ns:item_1-v.2 id=\"a&amp;b\" alt = 'x&lt;y'>\n"
        "  <!-- body comment -->"
        "  hello <![CDATA[<raw>&text]]> world"
        "  <self-close k='v'/>\n"
        "</ns:item_1-v.2   >"};

    XmlNode root{};
    ASSERT_EQ(XmlLite::parse(xml, root), XmlError::Ok);
    EXPECT_EQ(root.tag, "ns:item_1-v.2");
    EXPECT_EQ(root.attr("id"), "a&b");
    EXPECT_EQ(root.attr("alt"), "x<y");
    EXPECT_NE(root.text.find("hello <raw>&text world"), std::string::npos);
    ASSERT_EQ(root.children.size(), 1U);
    EXPECT_EQ(root.children[0U].tag, "self-close");
    EXPECT_EQ(root.children[0U].attr("k"), "v");
    EXPECT_TRUE(root.children[0U].text.empty());
}

TEST(XmlLiteTest, ParseEmptyAndPrologOnlyInputs) {
    XmlNode root{};
    root.tag = "stale";

    EXPECT_EQ(XmlLite::parse("", root), XmlError::EmptyInput);
    EXPECT_TRUE(root.tag.empty());
    EXPECT_EQ(XmlLite::parse(" \t\r\n ", root), XmlError::EmptyInput);
    EXPECT_EQ(XmlLite::parse("<?xml version=\"1.0\"?><!-- only comment -->", root),
              XmlError::EmptyInput);
    EXPECT_EQ(XmlLite::parse("\xEF\xBB\xBF", root), XmlError::EmptyInput);
}

TEST(XmlLiteTest, ParsePayloadAndDepthBounds) {
    XmlNode root{};

    // Depth exactly kMaxDepth succeeds; kMaxDepth + 1 fails.
    EXPECT_EQ(XmlLite::parse(buildNestedXml(XmlLite::kMaxDepth), root), XmlError::Ok);
    EXPECT_EQ(XmlLite::parse(buildNestedXml(XmlLite::kMaxDepth + 1U), root),
              XmlError::DepthLimitExceeded);

    // Payload exceeding kMaxPayloadBytes fails immediately.
    std::string oversized(XmlLite::kMaxPayloadBytes + 1U, ' ');
    oversized[0U] = '<';
    oversized[1U] = 'a';
    oversized[2U] = '/';
    oversized[3U] = '>';
    EXPECT_EQ(XmlLite::parse(oversized, root), XmlError::PayloadTooLarge);

    // Payload exactly kMaxPayloadBytes parses cleanly.
    std::string exactMax(XmlLite::kMaxPayloadBytes, ' ');
    exactMax[0U] = '<';
    exactMax[1U] = 'a';
    exactMax[2U] = '/';
    exactMax[3U] = '>';
    EXPECT_EQ(XmlLite::parse(exactMax, root), XmlError::Ok);
    EXPECT_EQ(root.tag, "a");
}

TEST(XmlLiteTest, ParseRejectsForbiddenConstructsCaseInsensitive) {
    XmlNode root{};
    EXPECT_EQ(XmlLite::parse("<!DOCTYPE foo><a/>", root), XmlError::ForbiddenConstruct);
    EXPECT_EQ(XmlLite::parse("<!docType foo><a/>", root), XmlError::ForbiddenConstruct);
    EXPECT_EQ(XmlLite::parse("<!ENTITY x 'y'><a/>", root), XmlError::ForbiddenConstruct);
    EXPECT_EQ(XmlLite::parse("<a><!entity x 'y'></a>", root), XmlError::ForbiddenConstruct);
}

TEST(XmlLiteTest, ParseRejectsMalformedSyntax) {
    const std::string_view badCases[]{
        "plain text",
        "<?xml version=\"1.0\"",
        "<!-- unclosed prolog comment",
        "<",
        "<>",
        "<a",
        "<a attr",
        "<a =\"v\"/>",
        "<a attr \"v\"/>",
        "<a attr=v/>",
        "<a attr=",
        "<a attr=\"",
        "<a attr=\"unterminated/>",
        "<a attr='unterminated/>",
        "<a>",
        "<a>text",
        "<a><!-- unclosed body comment",
        "<a><![CDATA[unclosed",
        "<a></b>",
        "<a></a",
        "<a><b></a>",
        "<a></a !>",
    };

    for (std::string_view bad : badCases) {
        XmlNode root{};
        EXPECT_EQ(XmlLite::parse(bad, root), XmlError::MalformedSyntax) << "Input: " << bad;
    }
}

TEST(XmlLiteTest, SerializeFormattingAndRoundTrip) {
    XmlNode empty{};
    empty.tag = "empty";
    EXPECT_EQ(XmlLite::serialize(empty),
              "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<empty/>\n");

    XmlNode root{};
    root.tag = "movie";
    root.attrs.emplace_back("title", "A & \"B\"");
    root.text = "ignored when children exist";

    XmlNode plot{};
    plot.tag = "plot";
    plot.text = "Line <1> & '2'";
    root.children.push_back(plot);

    XmlNode flag{};
    flag.tag = "watched";
    root.children.push_back(flag);

    const std::string serialized{XmlLite::serialize(root)};
    const std::string expected{
        "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"
        "<movie title=\"A &amp; &quot;B&quot;\">\n"
        "  <plot>Line &lt;1&gt; &amp; &apos;2&apos;</plot>\n"
        "  <watched/>\n"
        "</movie>\n"};
    EXPECT_EQ(serialized, expected);

    XmlNode parsed{};
    ASSERT_EQ(XmlLite::parse(serialized, parsed), XmlError::Ok);
    EXPECT_EQ(parsed.tag, "movie");
    EXPECT_EQ(parsed.attr("title"), "A & \"B\"");
    ASSERT_EQ(parsed.children.size(), 2U);
    EXPECT_EQ(parsed.children[0U].tag, "plot");
    EXPECT_EQ(parsed.children[0U].text, "Line <1> & '2'");
    EXPECT_EQ(parsed.children[1U].tag, "watched");
    EXPECT_TRUE(parsed.children[1U].text.empty());
}

TEST(XmlLiteTest, SerializeStopsAtMaxDepth) {
    XmlNode leaf{};
    leaf.tag = "n";
    XmlNode current{std::move(leaf)};
    for (std::size_t i{0U}; i < XmlLite::kMaxDepth + 5U; ++i) {
        XmlNode parent{};
        parent.tag = "n";
        parent.children.push_back(std::move(current));
        current = std::move(parent);
    }

    const std::string serialized{XmlLite::serialize(current)};
    // serializeNode starts at depth 0 and stops at depth > kMaxDepth (33 nodes emitted),
    // which exceeds parse()'s 1-based kMaxDepth limit.
    XmlNode parsed{};
    EXPECT_EQ(XmlLite::parse(serialized, parsed), XmlError::DepthLimitExceeded);
}

TEST(XmlLiteTest, MultipleRootsTrailingTextAndEquivalence) {
    // Self-closing and empty paired elements produce identical XmlNode trees.
    XmlNode selfClose{};
    XmlNode paired{};
    ASSERT_EQ(XmlLite::parse("<a/>", selfClose), XmlError::Ok);
    ASSERT_EQ(XmlLite::parse("<a></a>", paired), XmlError::Ok);
    EXPECT_EQ(selfClose.tag, paired.tag);
    EXPECT_EQ(selfClose.text, paired.text);
    EXPECT_EQ(selfClose.attrs, paired.attrs);
    EXPECT_EQ(selfClose.children.size(), paired.children.size());

    // Current parser stops after the first root element without rejecting trailing content.
    XmlNode multi{};
    EXPECT_EQ(XmlLite::parse("<a/><b/>", multi), XmlError::Ok);
    EXPECT_EQ(multi.tag, "a");

    XmlNode trailing{};
    EXPECT_EQ(XmlLite::parse("<a/> trailing", trailing), XmlError::Ok);
    EXPECT_EQ(trailing.tag, "a");
}

TEST(XmlLiteTest, AttributeEdgesDuplicateNewlineAndGt) {
    XmlNode root{};
    ASSERT_EQ(XmlLite::parse("<a x=\"1\" x=\"2\" b=\"\" c='\n\t' d=\"x>y\"/>", root),
              XmlError::Ok);
    EXPECT_EQ(root.attr("x"), "1");
    EXPECT_TRUE(root.attr("b").empty());
    EXPECT_EQ(root.attr("c"), "\n\t");
    EXPECT_EQ(root.attr("d"), "x>y");

    EXPECT_EQ(XmlLite::parse("<a &amp;=\"1\"/>", root), XmlError::MalformedSyntax);
    EXPECT_EQ(XmlLite::parse("<&amp;/>", root), XmlError::MalformedSyntax);
}

TEST(XmlLiteTest, CommentCdataAndPiEdgeCases) {
    XmlNode root{};
    ASSERT_EQ(XmlLite::parse("<!----><!-- a<b>c --><!-- -- --><a/>", root), XmlError::Ok);
    EXPECT_EQ(root.tag, "a");

    ASSERT_EQ(XmlLite::parse("<?" "?><?pi a?b>c?><a><![CDATA[]]><![CDATA[x]y]]><![CDATA[z]]></a>",
                             root),
              XmlError::Ok);
    EXPECT_EQ(root.text, "x]yz");

    // CDATA in prolog and PI inside element body are rejected as malformed.
    EXPECT_EQ(XmlLite::parse("<![CDATA[x]]><a/>", root), XmlError::MalformedSyntax);
    EXPECT_EQ(XmlLite::parse("<a><?pi x?></a>", root), XmlError::MalformedSyntax);
}

TEST(XmlLiteTest, TagNamesNulAndLineEndingNormalization) {
    XmlNode root{};
    // Current name tokenizer accepts digits, '-', and '.' as the first character.
    EXPECT_EQ(XmlLite::parse("<1a/>", root), XmlError::Ok);
    EXPECT_EQ(XmlLite::parse("<-a/>", root), XmlError::Ok);
    EXPECT_EQ(XmlLite::parse("<.a/>", root), XmlError::Ok);

    // Embedded NUL and CR/CRLF are preserved verbatim.
    const std::string withNul{"<a>x\0y</a>", 10U};
    ASSERT_EQ(XmlLite::parse(withNul, root), XmlError::Ok);
    EXPECT_EQ(root.text.size(), 3U);

    ASSERT_EQ(XmlLite::parse("<a k=\"1\r\n2\">r\r\nn\r</a>", root), XmlError::Ok);
    EXPECT_EQ(root.attr("k"), "1\r\n2");
    EXPECT_EQ(root.text, "r\r\nn\r");
}

TEST(XmlLiteTest, NumericRefSurrogatesAndOverflow) {
    // Upper bound U+10FFFF emits 4-byte UTF-8; U+110000 is dropped.
    EXPECT_EQ(XmlLite::unescapeXml("&#x10FFFF;"), "\xF4\x8F\xBF\xBF");
    EXPECT_EQ(XmlLite::unescapeXml("&#x110000;"), "");
    // Surrogate codepoints are currently encoded as UTF-8 bytes without rejection.
    EXPECT_FALSE(XmlLite::unescapeXml("&#xD800;").empty());
    EXPECT_FALSE(XmlLite::unescapeXml("&#xDFFF;").empty());
    // Overlong decimal numeric ref (> 12 bytes from '&' to ';') is emitted verbatim.
    EXPECT_EQ(XmlLite::unescapeXml("&#99999999999;"), "&#99999999999;");
}

TEST(XmlLiteTest, XxeExpansionAndFalsePositiveCharacterization) {
    XmlNode root{};
    const std::string billionLaughs{
        "<!DOCTYPE lolz [<!ENTITY lol \"lol\">"
        "<!ENTITY lol2 \"&lol;&lol;\">]><lolz>&lol2;</lolz>"};
    EXPECT_EQ(XmlLite::parse(billionLaughs, root), XmlError::ForbiddenConstruct);

    // Upfront substring scan also rejects DOCTYPE/ENTITY inside attributes and CDATA.
    EXPECT_EQ(XmlLite::parse("<a b=\"<!DOCTYPE foo>\"/>", root), XmlError::ForbiddenConstruct);
    EXPECT_EQ(XmlLite::parse("<a><![CDATA[<!ENTITY x 'y'>]]></a>", root),
              XmlError::ForbiddenConstruct);
}

TEST(XmlLiteTest, FlatDocumentLargeSiblingStress) {
    constexpr std::size_t kCount{10000U};
    std::string xml{"<root>"};
    xml.reserve(kCount * 28U);
    for (std::size_t i{0U}; i < kCount; ++i) {
        xml.append("<item i=\"");
        xml.append(std::to_string(i));
        xml.append("\">text</item>");
    }
    xml.append("</root>");

    XmlNode root{};
    ASSERT_EQ(XmlLite::parse(xml, root), XmlError::Ok);
    ASSERT_EQ(root.children.size(), kCount);
    EXPECT_EQ(root.children.front().attr("i"), "0");
    EXPECT_EQ(root.children.back().attr("i"), "9999");

    const std::string roundTrip{XmlLite::serialize(root)};
    EXPECT_FALSE(roundTrip.empty());
}

} // namespace tfm::media::test
