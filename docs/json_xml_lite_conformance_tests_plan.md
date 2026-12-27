# JsonLite & XmlLite Conformance Test Plan

Additive test-only plan expanding [TestJsonLite.cpp](../tests/FileCoreTests/TestJsonLite.cpp) and [TestXmlLite.cpp](../tests/MediaCoreTests/TestXmlLite.cpp) with cases derived from **RFC 8259 / `nst/JSONTestSuite` / `nlohmann/json`** and **W3C XML 1.0 Conformance / Expat / `pugixml`**.

> **Scope:** Tests only — zero production code changes in [JsonLite.cpp](../libs/FileCore/JsonLite.cpp) or [XmlLite.cpp](../libs/MediaCore/XmlLite.cpp). Where current parser behavior diverges from strict RFC/W3C specs, tests lock current behavior as characterization checks and record follow-up candidates separately.

---

## 1. Test Coverage Architecture

### ASCII Diagram

```text
+-----------------------------------------------------------------------+
|              JSONLITE & XMLLITE CONFORMANCE TEST MATRIX               |
|                                                                       |
|  [JsonLite -> tests/FileCoreTests/TestJsonLite.cpp]                   |
|    • RFC 8259 whitespace, BOM, scalars, multiple roots                |
|    • Control chars (0x00..0x1F), \u0000, surrogate-pair edges         |
|    • Duplicate/empty/escaped/UTF-8 keys & heterogeneous find()        |
|    • Non-standard syntax (comments, NaN/Inf, +1, .5, 0x1, 1e+)        |
|    • Object-nesting depth bounds & number underflow/overflow          |
|                                                                       |
|  [XmlLite -> tests/MediaCoreTests/TestXmlLite.cpp]                    |
|    • Multiple roots, trailing text, <a/> vs <a></a> equivalence       |
|    • Duplicate/empty/multiline/'>' attrs, embedded NUL, CRLF/CR       |
|    • Comment/CDATA/PI edges & tag-name boundary chars                 |
|    • Numeric ref surrogates (U+D800..U+DFFF) & overflow               |
|    • XXE/Billion Laughs & flat sibling stress (10,000+ nodes)         |
+-----------------------------------------------------------------------+
```

### Mermaid Diagram

```mermaid
flowchart TD
    Plan["Conformance Test Plan"] --> J["JsonLite (FileCoreTests)"]
    Plan --> X["XmlLite (MediaCoreTests)"]
    J --> J1["RFC 8259 Syntax & Root Rules"]
    J --> J2["Unicode, Surrogates & Control Chars"]
    J --> J3["Keys, Object Depth & Numeric Edges"]
    X --> X1["Structural & Attribute Edges"]
    X --> X2["Comments, CDATA, PI & Refs"]
    X --> X3["XXE Defense & Flat-Document Stress"]
    J1 & J2 & J3 --> Gate["CTest + IWYU + Function-Length Gate"]
    X1 & X2 & X3 --> Gate
```

---

## 2. Planned Additions: `JsonLite`

Target file: [TestJsonLite.cpp](../tests/FileCoreTests/TestJsonLite.cpp) (all new tests under `JsonLiteTests.*`).

| # | Test Case | Inputs / Vectors | Expected Behavior |
| :- | :--- | :--- | :--- |
| 1 | `DuplicateKeysAndSpecialKeyLookup` | `{"a":1,"a":2}`, `{"":1,"a\nb\"c":2,"\u00e9":3}` | Duplicate key keeps deterministic value; empty, escaped, and UTF-8 `string_view` keys resolve via `find()` |
| 2 | `RejectsBomNonJsonWsAndControlChars` | `\xEF\xBB\xBF{}`, `\f{}`, `\v{}`, `\xC2\xA0{}`, unescaped `0x00`..`0x1F` loop | `MalformedSyntax` for BOM, non-RFC whitespace, and all unescaped control bytes |
| 3 | `EscapedNullAndSurrogatePairEdges` | `\u0000`, `\uDC00`, `\uDC00\uD800`, `\uD83D\uD83D`, `\uD83D\uDE` | Lock current behavior for `\u0000` and malformed/lone surrogates; truncated second surrogate -> `MalformedSyntax` |
| 4 | `RejectsNonStandardSyntaxAndMultiRoot` | `/*c*/{}`, `//c\n{}`, `'a'`, `{a:1}`, `NaN`, `Infinity`, `-Infinity`, `+1`, `.5`, `0x1`, `1e+`, `1e-`, `1 2`, `{} {}`, `truefalse` | All return `MalformedSyntax` |
| 5 | `AllowsScalarRootsAndChecksObjectDepth` | `true`, `false`, `null`, `42`, `"str"`; nested `{"a":...}` at `maxDepth` and `maxDepth + 1` | Scalar roots return `Ok` with matching `kind`; object depth matches array depth cap |
| 6 | `HandlesNumberUnderflowAndNegativeZero` | `1e-400`, `-0`, `-0.0e0`, `1e309` | `1e-400`, `-0`, `-0.0e0` parse cleanly; `1e309` -> `MalformedSyntax` |

---

## 3. Planned Additions: `XmlLite`

Target file: [TestXmlLite.cpp](../tests/MediaCoreTests/TestXmlLite.cpp) (all new tests under `XmlLiteTest.*`).

| # | Test Case | Inputs / Vectors | Expected Behavior |
| :- | :--- | :--- | :--- |
| 1 | `MultipleRootsTrailingTextAndEquivalence` | `<a/><b/>`, `<a/> trailing`, `<a/>` vs `<a></a>` | `<a/>` and `<a></a>` produce identical `XmlNode` trees; lock current first-root-stop behavior |
| 2 | `AttributeEdgesDuplicateNewlineAndGt` | `<a x="1" x="2"/>`, `<a b="" c='\n\t'/>`, `<a b="x>y"/>`, `<a &amp;="1"/>`, `<&amp;/>` | Duplicate attr lookup returns first match; empty/`\n\t`/`>` attr values preserved; entity in tag/attr name -> `MalformedSyntax` |
| 3 | `CommentCdataAndPiEdgeCases` | `<!---->`, `<!-- a<b>c -->`, `<!-- -- -->`, `<![CDATA[]]>`, `<![CDATA[a]b]]c]]>`, adjacent CDATA, prolog CDATA, `<??>`, `<?pi a?b>c?>`, body PI | Lock exact parse result for each construct (prolog CDATA and body PI -> `MalformedSyntax`) |
| 4 | `TagNamesNulAndLineEndingNormalization` | `<1a/>`, `<-a/>`, `<.a/>`, embedded `\0`, `\r\n` and `\r` in text/attrs | Lock current name-char acceptance, embedded NUL, and raw CR/CRLF preservation |
| 5 | `NumericRefSurrogatesAndOverflow` | `&#xD800;`, `&#xDFFF;`, `&#x10FFFF;`, `&#x110000;`, `&#99999999999;` | Verify valid/invalid codepoint handling and no integer overflow under `semi - pos <= 12U` |
| 6 | `XxeExpansionAndFalsePositiveCharacterization` | Nested `<!DOCTYPE`/`<!ENTITY` payload; `<a b="<!DOCTYPE foo>"/>`; `<![CDATA[<!ENTITY x 'y'>]]>` | All return `ForbiddenConstruct` under current upfront `containsIgnoreCase` scan |
| 7 | `FlatDocumentLargeSiblingStress` | `10,000` `<item i="N">text</item>` siblings inside `<root>` | Parses and serializes cleanly with exact child count |

---

## 4. Known Parser Quirks to Document (Out of Scope for Test-Only PR)

These are **not** changed in this plan; they can be scheduled as separate TDD bug-fix tasks if desired:

1. `JsonLite`: lone high surrogate (`\uD83D`) currently returns `Ok` instead of `MalformedSyntax`.
2. `XmlLite`: `unescapeXml("x&y&lt;z")` pairs the first `&` with the `;` of `&lt;`.
3. `XmlLite`: `serializeNode` starts at depth `0` (`<= kMaxDepth`, 33 levels) vs `parse()` starting at depth `1` (max 32 levels).
4. `XmlLite`: `parse()` stops at the closing tag of the first root element without rejecting trailing garbage or a second root.
5. `XmlLite`: upfront `containsIgnoreCase` triggers `ForbiddenConstruct` even inside CDATA or attribute strings.

---

## 5. Verification Steps

1. Add the 6 `JsonLiteTests.*` tests to [TestJsonLite.cpp](../tests/FileCoreTests/TestJsonLite.cpp) -> verify: `cmake --build build --config RelWithDebInfo --target TestFileCore && .\build\tests\FileCoreTests\RelWithDebInfo\TestFileCore.exe --gtest_filter="JsonLiteTests.*" --gtest_brief=1`.
2. Add the 7 `XmlLiteTest.*` tests to [TestXmlLite.cpp](../tests/MediaCoreTests/TestXmlLite.cpp) -> verify: `cmake --build build --config RelWithDebInfo --target TestMediaCore && .\build\tests\MediaCoreTests\RelWithDebInfo\TestMediaCore.exe --gtest_filter="XmlLiteTest.*" --gtest_brief=1`.
3. Run static checks -> verify:
   - `python .agents/skills/iwyu-cstdint/scripts/verify_iwyu_cstdint.py --files tests/FileCoreTests/TestJsonLite.cpp tests/MediaCoreTests/TestXmlLite.cpp --strict`
   - `python scripts/verify_function_lengths.py tests/FileCoreTests tests/MediaCoreTests`
   - `python .agents/skills/relative-paths-docs/scripts/verify_relative_paths.py --strict`
4. Run full CTest suite -> verify: `ctest --test-dir build -C RelWithDebInfo --output-on-failure` (100% pass, 0 warnings).
