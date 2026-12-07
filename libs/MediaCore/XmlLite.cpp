/// @file XmlLite.cpp
/// @brief Implementation of bounded-depth XmlLite parser and serializer.
#include "XmlLite.h"

#include <cstddef>
#include <cstdint>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "AsciiUtils.h"

namespace tfm::media {

namespace {

bool isXmlSpace(char ch) noexcept {
    return (ch == ' ') || (ch == '\t') || (ch == '\r') || (ch == '\n');
}

bool isNameChar(char ch) noexcept {
    return tfm::file::isAsciiAlpha(ch) || tfm::file::isAsciiDigit(ch) ||
           (ch == '_') || (ch == '-') || (ch == ':') || (ch == '.');
}

bool containsIgnoreCase(std::string_view haystack, std::string_view needle) noexcept {
    if (needle.empty() || needle.size() > haystack.size()) {
        return false;
    }
    const std::size_t limit{haystack.size() - needle.size()};
    for (std::size_t idx{0U}; idx <= limit; ++idx) {
        if (tfm::file::equalsIgnoreCase(haystack.substr(idx, needle.size()), needle)) {
            return true;
        }
    }
    return false;
}

void appendUtf8Codepoint(std::uint32_t cp, std::string& out) {
    if (cp == 0U || cp > 0x10FFFFU) {
        return;
    }
    if (cp <= 0x7FU) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFU) {
        out.push_back(static_cast<char>(0xC0U | ((cp >> 6U) & 0x1FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else if (cp <= 0xFFFFU) {
        out.push_back(static_cast<char>(0xE0U | ((cp >> 12U) & 0x0FU)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    } else {
        out.push_back(static_cast<char>(0xF0U | ((cp >> 18U) & 0x07U)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 12U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU)));
        out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
    }
}

class Parser final {
public:
    explicit Parser(std::string_view src) noexcept : src_{src} {}

    [[nodiscard]] XmlError parseDocument(XmlNode& outRoot) {
        // Strip UTF-8 BOM if present.
        if (src_.size() >= 3U &&
            static_cast<std::uint8_t>(src_[0]) == 0xEFU &&
            static_cast<std::uint8_t>(src_[1]) == 0xBBU &&
            static_cast<std::uint8_t>(src_[2]) == 0xBFU) {
            pos_ = 3U;
        }

        const XmlError prologErr{skipProlog()};
        if (prologErr != XmlError::Ok) {
            return prologErr;
        }
        if (pos_ >= src_.size()) {
            return XmlError::EmptyInput;
        }
        return parseElement(outRoot, 1U);
    }

private:
    void skipWs() noexcept {
        while (pos_ < src_.size() && isXmlSpace(src_[pos_])) {
            ++pos_;
        }
    }

    [[nodiscard]] XmlError skipProlog() noexcept {
        for (;;) {
            skipWs();
            if (pos_ >= src_.size()) {
                return XmlError::Ok;
            }
            if (startsWith("<?")) {
                const std::size_t end{src_.find("?>", pos_ + 2U)};
                if (end == std::string_view::npos) {
                    return XmlError::MalformedSyntax;
                }
                pos_ = end + 2U;
                continue;
            }
            if (startsWith("<!--")) {
                const std::size_t end{src_.find("-->", pos_ + 4U)};
                if (end == std::string_view::npos) {
                    return XmlError::MalformedSyntax;
                }
                pos_ = end + 3U;
                continue;
            }
            return XmlError::Ok;
        }
    }

    [[nodiscard]] bool startsWith(std::string_view prefix) const noexcept {
        if (prefix.size() > (src_.size() - pos_)) {
            return false;
        }
        return src_.substr(pos_, prefix.size()) == prefix;
    }

    [[nodiscard]] std::string_view readName() noexcept {
        const std::size_t start{pos_};
        while (pos_ < src_.size() && isNameChar(src_[pos_])) {
            ++pos_;
        }
        return src_.substr(start, pos_ - start);
    }

    [[nodiscard]] XmlError parseElement(XmlNode& outNode, std::size_t depth) {
        // Explicit internal recursion depth bound inside the recursive function.
        if (depth > XmlLite::kMaxDepth) {
            return XmlError::DepthLimitExceeded;
        }

        if (pos_ >= src_.size() || src_[pos_] != '<') {
            return XmlError::MalformedSyntax;
        }
        ++pos_;

        const std::string_view tag{readName()};
        if (tag.empty()) {
            return XmlError::MalformedSyntax;
        }
        outNode.tag = std::string{tag};

        // Parse attributes until '>' or '/>'.
        for (;;) {
            skipWs();
            if (pos_ >= src_.size()) {
                return XmlError::MalformedSyntax;
            }
            if (startsWith("/>")) {
                pos_ += 2U;
                return XmlError::Ok;
            }
            if (src_[pos_] == '>') {
                ++pos_;
                break;
            }

            const std::string_view attrName{readName()};
            if (attrName.empty()) {
                return XmlError::MalformedSyntax;
            }
            skipWs();
            if (pos_ >= src_.size() || src_[pos_] != '=') {
                return XmlError::MalformedSyntax;
            }
            ++pos_;
            skipWs();
            if (pos_ >= src_.size() || (src_[pos_] != '"' && src_[pos_] != '\'')) {
                return XmlError::MalformedSyntax;
            }
            const char quote{src_[pos_]};
            ++pos_;
            const std::size_t valStart{pos_};
            const std::size_t valEnd{src_.find(quote, valStart)};
            if (valEnd == std::string_view::npos) {
                return XmlError::MalformedSyntax;
            }
            const std::string_view rawVal{src_.substr(valStart, valEnd - valStart)};
            outNode.attrs.emplace_back(std::string{attrName}, XmlLite::unescapeXml(rawVal));
            pos_ = valEnd + 1U;
        }

        // Parse element body: text, CDATA, comments, and child elements.
        for (;;) {
            if (pos_ >= src_.size()) {
                return XmlError::MalformedSyntax;
            }
            if (startsWith("</")) {
                pos_ += 2U;
                const std::string_view closeTag{readName()};
                skipWs();
                if (pos_ >= src_.size() || src_[pos_] != '>' || closeTag != outNode.tag) {
                    return XmlError::MalformedSyntax;
                }
                ++pos_;
                return XmlError::Ok;
            }
            if (startsWith("<!--")) {
                const std::size_t end{src_.find("-->", pos_ + 4U)};
                if (end == std::string_view::npos) {
                    return XmlError::MalformedSyntax;
                }
                pos_ = end + 3U;
                continue;
            }
            if (startsWith("<![CDATA[")) {
                const std::size_t end{src_.find("]]>", pos_ + 9U)};
                if (end == std::string_view::npos) {
                    return XmlError::MalformedSyntax;
                }
                outNode.text.append(src_.substr(pos_ + 9U, end - (pos_ + 9U)));
                pos_ = end + 3U;
                continue;
            }
            if (src_[pos_] == '<') {
                XmlNode child{};
                const XmlError err{parseElement(child, depth + 1U)};
                if (err != XmlError::Ok) {
                    return err;
                }
                outNode.children.push_back(std::move(child));
                continue;
            }

            const std::size_t nextLt{src_.find('<', pos_)};
            if (nextLt == std::string_view::npos) {
                return XmlError::MalformedSyntax;
            }
            const std::string_view rawText{src_.substr(pos_, nextLt - pos_)};
            outNode.text.append(XmlLite::unescapeXml(rawText));
            pos_ = nextLt;
        }
    }

    std::string_view src_{};
    std::size_t pos_{0U};
};

void writeIndent(std::size_t depth, std::string& out) {
    out.append(depth * 2U, ' ');
}

void serializeNode(const XmlNode& node, std::size_t depth, std::string& out) {
    if (depth > XmlLite::kMaxDepth) {
        return;
    }

    writeIndent(depth, out);
    out.push_back('<');
    out.append(node.tag);
    for (const auto& kv : node.attrs) {
        out.push_back(' ');
        out.append(kv.first);
        out.append("=\"");
        out.append(XmlLite::escapeXml(kv.second));
        out.push_back('"');
    }

    if (node.children.empty() && node.text.empty()) {
        out.append("/>\n");
        return;
    }

    out.push_back('>');
    if (!node.children.empty()) {
        out.push_back('\n');
        for (const XmlNode& child : node.children) {
            serializeNode(child, depth + 1U, out);
        }
        writeIndent(depth, out);
    } else {
        out.append(XmlLite::escapeXml(node.text));
    }

    out.append("</");
    out.append(node.tag);
    out.append(">\n");
}

} // namespace

std::string_view XmlNode::attr(std::string_view name) const noexcept {
    for (const auto& kv : attrs) {
        if (kv.first == name) {
            return kv.second;
        }
    }
    return std::string_view{};
}

const XmlNode* XmlNode::findChild(std::string_view childTag) const noexcept {
    for (const XmlNode& child : children) {
        if (child.tag == childTag) {
            return &child;
        }
    }
    return nullptr;
}

XmlError XmlLite::parse(std::string_view xml, XmlNode& outRoot) {
    outRoot = XmlNode{};
    if (xml.empty()) {
        return XmlError::EmptyInput;
    }
    if (xml.size() > kMaxPayloadBytes) {
        return XmlError::PayloadTooLarge;
    }

    // Reject DTD and ENTITY declarations upfront to prevent XXE and expansion attacks.
    if (containsIgnoreCase(xml, "<!DOCTYPE") || containsIgnoreCase(xml, "<!ENTITY")) {
        return XmlError::ForbiddenConstruct;
    }

    Parser parser{xml};
    return parser.parseDocument(outRoot);
}

std::string XmlLite::serialize(const XmlNode& root) {
    std::string out{"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n"};
    serializeNode(root, 0U, out);
    return out;
}

std::string XmlLite::escapeXml(std::string_view text) {
    std::string out{};
    out.reserve(text.size());
    for (char ch : text) {
        switch (ch) {
            case '&':
                out.append("&amp;");
                break;
            case '<':
                out.append("&lt;");
                break;
            case '>':
                out.append("&gt;");
                break;
            case '"':
                out.append("&quot;");
                break;
            case '\'':
                out.append("&apos;");
                break;
            default:
                out.push_back(ch);
                break;
        }
    }
    return out;
}

std::string XmlLite::unescapeXml(std::string_view text) {
    std::string out{};
    out.reserve(text.size());

    std::size_t pos{0U};
    while (pos < text.size()) {
        if (text[pos] != '&') {
            out.push_back(text[pos]);
            ++pos;
            continue;
        }

        const std::size_t semi{text.find(';', pos + 1U)};
        if (semi == std::string_view::npos || (semi - pos) > 12U) {
            out.push_back('&');
            ++pos;
            continue;
        }

        const std::string_view ent{text.substr(pos + 1U, semi - pos - 1U)};
        if (ent == "amp") {
            out.push_back('&');
        } else if (ent == "lt") {
            out.push_back('<');
        } else if (ent == "gt") {
            out.push_back('>');
        } else if (ent == "quot") {
            out.push_back('"');
        } else if (ent == "apos") {
            out.push_back('\'');
        } else if (ent.size() >= 2U && ent[0] == '#') {
            std::uint32_t cp{0U};
            bool valid{true};
            if (ent[1] == 'x' || ent[1] == 'X') {
                valid = (ent.size() > 2U);
                for (std::size_t i{2U}; i < ent.size() && valid; ++i) {
                    std::uint8_t nib{0U};
                    if (!tfm::file::parseHexNibble(ent[i], nib)) {
                        valid = false;
                    } else {
                        cp = (cp << 4U) | nib;
                    }
                }
            } else {
                for (std::size_t i{1U}; i < ent.size() && valid; ++i) {
                    if (!tfm::file::isAsciiDigit(ent[i])) {
                        valid = false;
                    } else {
                        cp = (cp * 10U) + static_cast<std::uint32_t>(ent[i] - '0');
                    }
                }
            }
            if (valid) {
                appendUtf8Codepoint(cp, out);
            } else {
                out.append(text.substr(pos, semi - pos + 1U));
            }
        } else {
            out.append(text.substr(pos, semi - pos + 1U));
        }

        pos = semi + 1U;
    }
    return out;
}

} // namespace tfm::media
