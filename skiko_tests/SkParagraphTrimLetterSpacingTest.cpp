#include "SkikoTest.h"

#include "include/core/SkRefCnt.h"
#include "include/core/SkScalar.h"
#include "include/core/SkString.h"
#include "modules/skparagraph/include/DartTypes.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphCache.h"
#include "modules/skparagraph/include/ParagraphStyle.h"
#include "modules/skparagraph/include/TextStyle.h"
#include "modules/skparagraph/src/ParagraphBuilderImpl.h"
#include "modules/skparagraph/utils/TestFontCollection.h"
#include "modules/skshaper/utils/FactoryHelpers.h"
#include "modules/skunicode/include/SkUnicode.h"
#include "tools/Resources.h"

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

using namespace skia::textlayout;

static sk_sp<SkUnicode> get_unicode() {
    auto factory = SkShapers::BestAvailable();
    return sk_ref_sp<SkUnicode>(factory->getUnicode());
}

// ParagraphStyle::setTrimLetterSpacingAtLineEdges(true): no letter spacing at the edges of a line.
// Every character in this font is as wide as the font size
static constexpr SkScalar kSquareSize = 10;

struct LetterSpacedText {
    const char* fText;
    SkScalar fLetterSpacing;
};

static sk_sp<FontCollection> make_square_font_collection(skiatest::Reporter* reporter) {
    auto fontCollection = sk_make_sp<TestFontCollection>(
            GetResourcePath("fonts").c_str(), /*testOnly=*/false, /*loadFonts=*/false);
    if (!fontCollection->addFontFromFile("ahem.ttf", "Square")) {
        ERRORF(reporter, "fonts/ahem.ttf not found");
        return nullptr;
    }
    return fontCollection;
}

static ParagraphStyle no_edge_spacing_style() {
    ParagraphStyle paragraphStyle;
    paragraphStyle.setApplyRoundingHack(false);
    paragraphStyle.setTrimLetterSpacingAtLineEdges(true);
    return paragraphStyle;
}

static std::unique_ptr<Paragraph> make_letter_spaced_paragraph(
        sk_sp<FontCollection> fontCollection,
        const ParagraphStyle& paragraphStyle,
        std::initializer_list<LetterSpacedText> texts,
        SkScalar width,
        SkScalar placeholderWidth = 0) {
    ParagraphBuilderImpl builder(paragraphStyle, std::move(fontCollection), get_unicode());
    for (const LetterSpacedText& text : texts) {
        if (text.fText == nullptr) {
            builder.addPlaceholder(PlaceholderStyle(placeholderWidth, kSquareSize,
                                                    PlaceholderAlignment::kBaseline,
                                                    TextBaseline::kAlphabetic, 0));
            continue;
        }
        TextStyle style;
        style.setFontFamilies({SkString("Square")});
        style.setFontSize(kSquareSize);
        style.setLetterSpacing(text.fLetterSpacing);
        builder.pushStyle(style);
        builder.addText(text.fText);
        builder.pop();
    }
    auto paragraph = builder.Build();
    paragraph->layout(width);
    return paragraph;
}

static bool nearly_equal(const std::vector<SkScalar>& a, const std::vector<SkScalar>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](SkScalar x, SkScalar y) {
        return SkScalarNearlyEqual(x, y, 0.01f);
    });
}

static std::string to_string(const std::vector<SkScalar>& values) {
    std::string result;
    for (SkScalar value : values) {
        result += std::to_string(value) + " ";
    }
    return result;
}

#define ASSERT_SCALARS(reporter, actual, ...)                                          \
    do {                                                                               \
        const std::vector<SkScalar> actualScalars = actual;                            \
        const std::vector<SkScalar> expectedScalars = __VA_ARGS__;                     \
        REPORTER_ASSERT(reporter, nearly_equal(actualScalars, expectedScalars),        \
                        "actual: %s, expected: %s",                                    \
                        to_string(actualScalars).c_str(),                              \
                        to_string(expectedScalars).c_str());                           \
    } while (false)

// The left and right sides of the box of each character
static std::vector<SkScalar> character_boxes(Paragraph* paragraph, unsigned start, unsigned end) {
    std::vector<SkScalar> result;
    for (unsigned i = start; i < end; ++i) {
        for (const TextBox& box : paragraph->getRectsForRange(
                     i, i + 1, RectHeightStyle::kTight, RectWidthStyle::kTight)) {
            result.push_back(box.rect.left());
            result.push_back(box.rect.right());
        }
    }
    return result;
}

// The left sides of the painted glyphs on the line, in the visual order
static std::vector<SkScalar> painted_glyphs(Paragraph* paragraph, int line = 0) {
    std::vector<SkScalar> result;
    paragraph->visit([&](int lineNumber, const Paragraph::VisitorInfo* info) {
        if (info == nullptr || lineNumber != line) {
            return;
        }
        for (int i = 0; i < info->count; ++i) {
            result.push_back(info->origin.fX + info->positions[i].fX);
        }
    });
    std::sort(result.begin(), result.end());
    return result;
}

static std::vector<SkScalar> extended_visited_glyphs(Paragraph* paragraph) {
    std::vector<SkScalar> result;
    paragraph->extendedVisit([&](int, const Paragraph::ExtendedVisitorInfo* info) {
        for (int i = 0; info != nullptr && i < info->count; ++i) {
            result.push_back(info->origin.fX + info->positions[i].fX);
        }
    });
    std::sort(result.begin(), result.end());
    return result;
}

static std::vector<SkScalar> line_widths(Paragraph* paragraph) {
    std::vector<LineMetrics> metrics;
    paragraph->getLineMetrics(metrics);
    std::vector<SkScalar> result;
    for (const LineMetrics& line : metrics) {
        result.push_back(line.fWidth);
    }
    return result;
}

DEF_TEST_SKIKO(trimLetterSpacingAtLineEdges_widths, reporter) {
    auto fontCollection = make_square_font_collection(reporter);
    if (!fontCollection) {
        return;
    }
    auto check = [&](std::initializer_list<LetterSpacedText> texts, SkScalar expected) {
        // The second one is too long for the shortcut that a single run line takes
        for (SkScalar width : {1000.0f, expected}) {
            auto paragraph = make_letter_spaced_paragraph(
                    fontCollection, no_edge_spacing_style(), texts, width);
            ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {expected});
            ASSERT_SCALARS(reporter,
                           (std::vector<SkScalar>{paragraph->getLongestLine(),
                                                  paragraph->getMinIntrinsicWidth(),
                                                  paragraph->getMaxIntrinsicWidth()}),
                           {expected, expected, expected});
        }
    };
    check({{"aaaa", 0}}, 40);
    check({{"aaaa", 4}}, 52);
    check({{"aaaa", -2}}, 34);
    check({{"a", 4}}, 10);
    check({{"a", -2}}, 10);
    // Half of the spacing between the differently spaced texts comes from each
    check({{"abc", 4}, {"de", 0}}, 60);
    check({{"abc", 0}, {"de", 4}}, 56);
    check({{"abc", 10}, {"de", 5}}, 82.5);
    check({{"a", 10}, {"b", -4}, {"c", 6}}, 34);
}

DEF_TEST_SKIKO(trimLetterSpacingAtLineEdges_positions, reporter) {
    auto fontCollection = make_square_font_collection(reporter);
    if (!fontCollection) {
        return;
    }
    auto check = [&](std::initializer_list<LetterSpacedText> texts,
                     const std::vector<SkScalar>& boxes,
                     const std::vector<SkScalar>& glyphs) {
        auto paragraph = make_letter_spaced_paragraph(
                fontCollection, no_edge_spacing_style(), texts, 1000);
        ASSERT_SCALARS(reporter, character_boxes(paragraph.get(), 0, glyphs.size()), boxes);
        ASSERT_SCALARS(reporter, painted_glyphs(paragraph.get()), glyphs);
        ASSERT_SCALARS(reporter, extended_visited_glyphs(paragraph.get()), glyphs);

        SkPath path;
        paragraph->getPath(0, &path);
        ASSERT_SCALARS(reporter,
                       (std::vector<SkScalar>{path.getBounds().left(), path.getBounds().right()}),
                       {glyphs.front(), glyphs.back() + kSquareSize});

        // The boundaries between the characters are in the middle of the spacing
        for (size_t i = 0; i < glyphs.size(); ++i) {
            const SkScalar left = boxes[2 * i];
            const SkScalar right = boxes[2 * i + 1];
            const int position = SkToInt(i);
            auto hit = paragraph->getGlyphPositionAtCoordinate(left + 1, 5);
            REPORTER_ASSERT(reporter, hit.position == position);
            hit = paragraph->getGlyphPositionAtCoordinate(right - 1, 5);
            REPORTER_ASSERT(reporter, hit.position == position + 1);
            Paragraph::GlyphInfo info;
            REPORTER_ASSERT(reporter, paragraph->getGlyphInfoAtUTF16Offset(i, &info));
            ASSERT_SCALARS(reporter,
                           (std::vector<SkScalar>{info.fGraphemeLayoutBounds.left(),
                                                  info.fGraphemeLayoutBounds.right()}),
                           {left, right});
        }
    };
    check({{"aaa", 4}}, {0, 12, 12, 26, 26, 38}, {0, 14, 28});
    check({{"aaa", -2}}, {0, 9, 9, 17, 17, 26}, {0, 8, 16});
    check({{"a", 4}}, {0, 10}, {0});
    check({{"ab", 10}, {"c", 4}}, {0, 15, 15, 35, 35, 47}, {0, 20, 37});
    check({{"ab", 10}, {"c", 0}}, {0, 15, 15, 35, 35, 45}, {0, 20, 35});
}

DEF_TEST_SKIKO(trimLetterSpacingAtLineEdges_lineBreaks, reporter) {
    auto fontCollection = make_square_font_collection(reporter);
    if (!fontCollection) {
        return;
    }
    auto layout = [&](std::initializer_list<LetterSpacedText> texts, SkScalar width) {
        return make_letter_spaced_paragraph(
                fontCollection, no_edge_spacing_style(), texts, width);
    };
    // "aa bb" takes 5 * 10 + 4 * 4 = 66
    auto paragraph = layout({{"aa bb", 4}}, 66);
    ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {66});
    ASSERT_SCALARS(reporter,
                   (std::vector<SkScalar>{paragraph->getMinIntrinsicWidth(),
                                          paragraph->getMaxIntrinsicWidth()}),
                   {24, 66});

    paragraph = layout({{"aa bb", 4}}, 65.9f);
    ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {24, 24});
    ASSERT_SCALARS(reporter,
                   (std::vector<SkScalar>{paragraph->getMinIntrinsicWidth(),
                                          paragraph->getMaxIntrinsicWidth()}),
                   {24, 66});
    // The second line also starts with no spacing, and the space keeps its own outside of the line
    ASSERT_SCALARS(reporter, painted_glyphs(paragraph.get(), 1), {0, 14});
    ASSERT_SCALARS(reporter,
                   character_boxes(paragraph.get(), 0, 5),
                   {0, 12, 12, 24, 24, 38, 0, 12, 12, 24});

    // A word as wide as the paragraph isn't broken
    paragraph = layout({{"aa bb", 4}}, 24);
    ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {24, 24});

    // A too long word
    paragraph = layout({{"aaaaa", 4}}, 38);
    ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {38, 24});

    // One character per line
    paragraph = layout({{"aaa", 4}}, 10);
    ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {10, 10, 10});

    // Negative spacing: the text that fits with the spacing after it has to fit without it as well
    paragraph = layout({{"aa bb", -2}}, 42);
    ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {42});
    paragraph = layout({{"aa bb", -2}}, 41);
    ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {18, 18});

    // Hard line breaks and an empty line
    paragraph = layout({{"aaa\n\nbb", 4}}, 1000);
    ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {38, 0, 24});
    ASSERT_SCALARS(reporter, (std::vector<SkScalar>{paragraph->getMaxIntrinsicWidth()}), {38});

    paragraph = layout({{"\n", 4}}, 1000);
    ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {0, 0});

    // Spaces on a line of their own are still the start of the text in the intrinsic width
    for (SkScalar width : {1000.0f, 31.0f}) {
        paragraph = layout({{" ", 0}, {"aa", 4}}, width);
        ASSERT_SCALARS(reporter, (std::vector<SkScalar>{paragraph->getMaxIntrinsicWidth()}), {36});
    }

    // Lines after the max lines still count in the intrinsic widths
    auto paragraphStyle = no_edge_spacing_style();
    paragraphStyle.setMaxLines(2);
    paragraph = make_letter_spaced_paragraph(
            fontCollection, paragraphStyle, {{"a\naa\nbbb cccc", 4}}, 1000);
    ASSERT_SCALARS(reporter,
                   (std::vector<SkScalar>{paragraph->getMinIntrinsicWidth(),
                                          paragraph->getMaxIntrinsicWidth()}),
                   {52, 108});
}

DEF_TEST_SKIKO(trimLetterSpacingAtLineEdges_alignment, reporter) {
    auto fontCollection = make_square_font_collection(reporter);
    if (!fontCollection) {
        return;
    }
    auto glyphs = [&](const char* text, TextAlign align, SkScalar spacing, SkScalar width) {
        auto paragraphStyle = no_edge_spacing_style();
        paragraphStyle.setTextAlign(align);
        auto paragraph = make_letter_spaced_paragraph(
                fontCollection, paragraphStyle, {{text, spacing}}, width);
        return painted_glyphs(paragraph.get());
    };
    ASSERT_SCALARS(reporter, glyphs("aaa", TextAlign::kLeft, 4, 100), {0, 14, 28});
    ASSERT_SCALARS(reporter, glyphs("aaa", TextAlign::kCenter, 4, 100), {31, 45, 59});
    ASSERT_SCALARS(reporter, glyphs("aaa", TextAlign::kRight, 4, 100), {62, 76, 90});
    ASSERT_SCALARS(reporter, glyphs("aaa", TextAlign::kCenter, -2, 100), {37, 45, 53});
    ASSERT_SCALARS(reporter, glyphs("aaa", TextAlign::kRight, -2, 100), {74, 82, 90});

    // "a b c" takes 66, and the next word doesn't fit
    auto paragraphStyle = no_edge_spacing_style();
    paragraphStyle.setTextAlign(TextAlign::kJustify);
    auto paragraph = make_letter_spaced_paragraph(
            fontCollection, paragraphStyle, {{"a b c ddd", 4}}, 76);
    ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {76, 38});
    auto boxes = character_boxes(paragraph.get(), 0, 5);
    ASSERT_SCALARS(reporter, (std::vector<SkScalar>{boxes.front(), boxes.back()}), {0, 76});
    auto painted = painted_glyphs(paragraph.get());
    ASSERT_SCALARS(reporter,
                   (std::vector<SkScalar>{painted[0], painted[2], painted[4]}),
                   {0, 33, 66});
}

DEF_TEST_SKIKO(trimLetterSpacingAtLineEdges_rightToLeft, reporter) {
    auto fontCollection = make_square_font_collection(reporter);
    if (!fontCollection) {
        return;
    }
    // The font has no Hebrew, but its missing glyph is just as wide
    for (TextDirection direction : {TextDirection::kLtr, TextDirection::kRtl}) {
        auto paragraphStyle = no_edge_spacing_style();
        paragraphStyle.setTextDirection(direction);
        paragraphStyle.setTextAlign(TextAlign::kLeft);
        auto paragraph = make_letter_spaced_paragraph(
                fontCollection, paragraphStyle, {{"אבג", 4}}, 1000);
        ASSERT_SCALARS(reporter, character_boxes(paragraph.get(), 0, 3), {26, 38, 12, 26, 0, 12});
        ASSERT_SCALARS(reporter, painted_glyphs(paragraph.get()), {0, 14, 28});

        paragraph = make_letter_spaced_paragraph(
                fontCollection, paragraphStyle, {{"אב", 10}, {"ג", 4}}, 1000);
        ASSERT_SCALARS(reporter, character_boxes(paragraph.get(), 0, 3), {32, 47, 12, 32, 0, 12});
        ASSERT_SCALARS(reporter, painted_glyphs(paragraph.get()), {0, 17, 37});
    }

    // The first right-to-left character is at the right edge of the line. The line is measured with
    // the spacing of the last one, which is the same here
    auto paragraph = make_letter_spaced_paragraph(
            fontCollection, no_edge_spacing_style(), {{"a", 0}, {"אב", 4}}, 1000);
    ASSERT_SCALARS(reporter, character_boxes(paragraph.get(), 0, 3), {0, 10, 24, 36, 10, 24});
    ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {36});
}

DEF_TEST_SKIKO(trimLetterSpacingAtLineEdges_cursiveScript, reporter) {
    auto fontCollection = make_square_font_collection(reporter);
    if (!fontCollection) {
        return;
    }
    // Arabic isn't letter spaced, so there is no spacing to exclude at its edges either.
    // The font has no Arabic, but its missing glyph is just as wide
    auto check = [&](std::initializer_list<LetterSpacedText> texts,
                     const std::vector<SkScalar>& boxes,
                     const std::vector<SkScalar>& glyphs) {
        auto paragraph = make_letter_spaced_paragraph(
                fontCollection, no_edge_spacing_style(), texts, 1000);
        const SkScalar width = 10 + glyphs.back();
        ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {width});
        ASSERT_SCALARS(reporter,
                       (std::vector<SkScalar>{paragraph->getMaxIntrinsicWidth()}), {width});
        ASSERT_SCALARS(reporter, character_boxes(paragraph.get(), 0, glyphs.size()), boxes);
        ASSERT_SCALARS(reporter, painted_glyphs(paragraph.get()), glyphs);
    };
    // A single style for the whole text
    check({{"سلم", 4}}, {20, 30, 10, 20, 0, 10}, {0, 10, 20});
    check({{"abسل", 4}}, {0, 12, 12, 26, 36, 46, 26, 36}, {0, 14, 26, 36});
    // Two styles
    check({{"سل", 4}, {"م", 6}}, {20, 30, 10, 20, 0, 10}, {0, 10, 20});
    check({{"ab", 4}, {"سل", 6}}, {0, 12, 12, 26, 36, 46, 26, 36}, {0, 14, 26, 36});
}

DEF_TEST_SKIKO(trimLetterSpacingAtLineEdges_invisibleCharacters, reporter) {
    auto fontCollection = make_square_font_collection(reporter);
    if (!fontCollection) {
        return;
    }
    // Zero width spaces without letter spacing take no space, so they aren't the edges of a line
    static constexpr const char* kInvisible = "​​​";
    auto check = [&](std::initializer_list<LetterSpacedText> texts,
                     SkScalar width,
                     const std::vector<SkScalar>& lineWidths,
                     SkScalar maxIntrinsicWidth) {
        auto paragraph = make_letter_spaced_paragraph(
                fontCollection, no_edge_spacing_style(), texts, width);
        ASSERT_SCALARS(reporter, line_widths(paragraph.get()), lineWidths);
        ASSERT_SCALARS(reporter,
                       (std::vector<SkScalar>{paragraph->getMaxIntrinsicWidth()}),
                       {maxIntrinsicWidth});
    };
    // "aa bb" takes 5 * 10 + 4 * 4 = 66
    // At the start and at the end of the text
    check({{kInvisible, 0}, {"aa bb", 4}, {kInvisible, 0}}, 1000, {66}, 66);
    check({{kInvisible, 0}, {"aa bb", 4}, {kInvisible, 0}}, 30, {24, 24}, 66);
    // At the end of a line, before the space where it breaks
    check({{"aa", 4}, {kInvisible, 0}, {" bb", 4}}, 1000, {66}, 66);
    check({{"aa", 4}, {kInvisible, 0}, {" bb", 4}}, 30, {24, 24}, 66);
    // At the start of a line, after the space where it breaks
    check({{"aa ", 4}, {kInvisible, 0}, {"bb", 4}}, 30, {24, 24}, 66);
    // Without any letter spacing
    check({{kInvisible, 0}, {"aa bb", 0}, {kInvisible, 0}}, 1000, {50}, 50);
}

DEF_TEST_SKIKO(trimLetterSpacingAtLineEdges_ellipsis, reporter) {
    auto fontCollection = make_square_font_collection(reporter);
    if (!fontCollection) {
        return;
    }
    auto paragraphStyle = no_edge_spacing_style();
    paragraphStyle.setMaxLines(1);
    paragraphStyle.setEllipsis(u"…");
    // The text takes 66
    auto paragraph = make_letter_spaced_paragraph(
            fontCollection, paragraphStyle, {{"aaaaa", 4}}, 66);
    REPORTER_ASSERT(reporter, !paragraph->didExceedMaxLines());
    ASSERT_SCALARS(reporter, painted_glyphs(paragraph.get()), {0, 14, 28, 42, 56});

    // The ellipsis takes the place of the line edge, so there is spacing between it and the text
    paragraph = make_letter_spaced_paragraph(
            fontCollection, paragraphStyle, {{"aaaaa", 4}}, 65);
    ASSERT_SCALARS(reporter, painted_glyphs(paragraph.get()), {0, 14, 28, 42, 54});
    ASSERT_SCALARS(reporter, (std::vector<SkScalar>{paragraph->getLongestLine()}), {64});

    // The same from right to left
    paragraphStyle.setTextDirection(TextDirection::kRtl);
    paragraphStyle.setTextAlign(TextAlign::kLeft);
    paragraph = make_letter_spaced_paragraph(
            fontCollection, paragraphStyle, {{"אבגדה", 4}}, 65);
    ASSERT_SCALARS(reporter, painted_glyphs(paragraph.get()), {0, 12, 26, 40, 54});
    ASSERT_SCALARS(reporter, (std::vector<SkScalar>{paragraph->getLongestLine()}), {64});
}

DEF_TEST_SKIKO(trimLetterSpacingAtLineEdges_placeholders, reporter) {
    auto fontCollection = make_square_font_collection(reporter);
    if (!fontCollection) {
        return;
    }
    // There is no spacing to exclude at the edge with a placeholder
    auto paragraph = make_letter_spaced_paragraph(
            fontCollection, no_edge_spacing_style(), {{nullptr, 0}, {"ab", 4}}, 1000, 20);
    ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {46});
    ASSERT_SCALARS(reporter, character_boxes(paragraph.get(), 0, 3), {0, 20, 20, 34, 34, 46});

    paragraph = make_letter_spaced_paragraph(
            fontCollection, no_edge_spacing_style(), {{"ab", 4}, {nullptr, 0}}, 1000, 20);
    ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {46});
    ASSERT_SCALARS(reporter, character_boxes(paragraph.get(), 0, 3), {0, 12, 12, 26, 26, 46});

    // The placeholder isn't a part of the word: "aaa" takes 50
    for (SkScalar width : {1000.0f, 50.0f}) {
        paragraph = make_letter_spaced_paragraph(
                fontCollection, no_edge_spacing_style(), {{nullptr, 0}, {"aaa", 10}}, width, 20);
        ASSERT_SCALARS(reporter, (std::vector<SkScalar>{paragraph->getMinIntrinsicWidth()}), {50});
        REPORTER_ASSERT(reporter, paragraph->lineNumber() == (width == 50 ? 2 : 1));
    }
}

DEF_TEST_SKIKO(trimLetterSpacingAtLineEdges_cache, reporter) {
    auto fontCollection = make_square_font_collection(reporter);
    if (!fontCollection) {
        return;
    }
    // The shaped text can't be reused between the two modes
    fontCollection->getParagraphCache()->turnOn(true);
    for (int i = 0; i < 2; ++i) {
        for (bool trim : {false, true}) {
            auto paragraphStyle = no_edge_spacing_style();
            paragraphStyle.setTrimLetterSpacingAtLineEdges(trim);
            auto paragraph = make_letter_spaced_paragraph(
                    fontCollection, paragraphStyle, {{"aaaa", 4}}, 1000);
            ASSERT_SCALARS(reporter, line_widths(paragraph.get()), {trim ? 52.0f : 56.0f});
        }
    }
}
