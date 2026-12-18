#include "SkikoTest.h"

#include "include/core/SkScalar.h"
#include "modules/skparagraph/include/Metrics.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphStyle.h"
#include "modules/skparagraph/include/TextStyle.h"
#include "modules/skparagraph/src/ParagraphBuilderImpl.h"
#include "modules/skparagraph/utils/TestFontCollection.h"
#include "modules/skshaper/utils/FactoryHelpers.h"
#include "modules/skunicode/include/SkUnicode.h"
#include "tools/Resources.h"

#include <cstring>
#include <vector>

using namespace skia::textlayout;

namespace {

struct Params {
    SkScalar fontSize = 20;
    SkScalar indent = 0;
    SkScalar letterSpacing = 0;
    TextAlign align = TextAlign::kLeft;
    TextDirection direction = TextDirection::kLtr;
    size_t maxLines = 0;
};

const char* kEllipsis = "\u2026";

class ExactFitFixture {
public:
    ExactFitFixture()
            : fUnicode(sk_ref_sp<SkUnicode>(SkShapers::BestAvailable()->getUnicode()))
            , fFonts(sk_make_sp<TestFontCollection>(
                      GetResourcePath("fonts").c_str(), false, true)) {}

    bool hasFonts() const { return fFonts->fontsFound() != 0; }

    std::unique_ptr<Paragraph> build(const char* text, const Params& params) const {
        ParagraphStyle style;
        style.turnHintingOff();
        style.setApplyRoundingHack(false);
        style.setTextAlign(params.align);
        style.setTextDirection(params.direction);
        TextIndent textIndent;
        textIndent.setFirstLine(params.indent);
        style.setTextIndent(textIndent);
        if (params.maxLines > 0) {
            style.setMaxLines(params.maxLines);
            style.setEllipsis(SkString(kEllipsis));
        }

        TextStyle textStyle;
        textStyle.setFontFamilies({SkString("Roboto")});
        textStyle.setFontSize(params.fontSize);
        textStyle.setLetterSpacing(params.letterSpacing);
        textStyle.setColor(SK_ColorBLACK);

        ParagraphBuilderImpl builder(style, fFonts, fUnicode);
        builder.pushStyle(textStyle);
        builder.addText(text, strlen(text));
        builder.pop();
        return builder.Build();
    }

    SkScalar measure(const char* text, Params params) const {
        params.indent = 0;
        params.align = TextAlign::kLeft;
        params.maxLines = 0;
        auto paragraph = this->build(text, params);
        paragraph->layout(10000);
        return paragraph->getMaxIntrinsicWidth();
    }

private:
    sk_sp<SkUnicode> fUnicode;
    sk_sp<TestFontCollection> fFonts;
};

std::vector<LineMetrics> lineMetrics(Paragraph* paragraph) {
    std::vector<LineMetrics> metrics;
    paragraph->getLineMetrics(metrics);
    return metrics;
}

SkScalar charLeft(Paragraph* paragraph, unsigned index) {
    auto boxes = paragraph->getRectsForRange(
            index, index + 1, RectHeightStyle::kTight, RectWidthStyle::kTight);
    return boxes.empty() ? SK_ScalarNaN : boxes[0].rect.fLeft;
}

}  // namespace

#define REQUIRE_FONTS(reporter, fixture)                        \
    if (!fixture.hasFonts()) {                                  \
        ERRORF(reporter, "requires fonts in resources/fonts/"); \
        return;                                                 \
    }

DEF_TEST_SKIKO(TextIndent_preservedAtExactFitWidth, reporter) {
    ExactFitFixture fixture;
    REQUIRE_FONTS(reporter, fixture)

    // Rounding makes the slack of a line that still fits slightly negative for some of these.
    const char* text = "Hello World Hello World";
    int fitted = 0;
    int lost = 0;
    for (int size = 0; size < 50; ++size) {
        for (int indent = 0; indent < 50; ++indent) {
            Params params;
            params.fontSize = 10 + size * 0.37f;
            params.indent = 5 + indent * 0.73f;
            auto paragraph = fixture.build(text, params);
            paragraph->layout(fixture.measure(text, params) + params.indent);
            auto metrics = lineMetrics(paragraph.get());
            if (metrics.size() != 1) {
                continue;
            }
            ++fitted;
            if (!SkScalarNearlyEqual(metrics[0].fLeft, params.indent, 0.01f)) {
                ++lost;
            }
        }
    }
    REPORTER_ASSERT(reporter, fitted > 2000, "Only %d cases fit on one line", fitted);
    REPORTER_ASSERT(reporter, lost == 0, "Indent lost in %d of %d cases", lost, fitted);
}

// A line with no slack must be placed like a line with a tiny amount of it.
DEF_TEST_SKIKO(TextIndent_exactFitMatchesSlackForAllAlignments, reporter) {
    ExactFitFixture fixture;
    REQUIRE_FONTS(reporter, fixture)

    const char* text = "Hello World";
    for (auto direction : {TextDirection::kLtr, TextDirection::kRtl}) {
        for (auto align : {TextAlign::kLeft, TextAlign::kRight, TextAlign::kCenter,
                           TextAlign::kJustify}) {
            Params params;
            params.indent = 44;
            params.align = align;
            params.direction = direction;
            SkScalar width = fixture.measure(text, params) + params.indent;

            auto exact = fixture.build(text, params);
            exact->layout(width);
            auto slack = fixture.build(text, params);
            slack->layout(width + 0.05f);
            auto exactMetrics = lineMetrics(exact.get());
            auto slackMetrics = lineMetrics(slack.get());
            REPORTER_ASSERT(reporter, exactMetrics.size() == 1 && slackMetrics.size() == 1);
            REPORTER_ASSERT(reporter,
                            SkScalarNearlyEqual(exactMetrics[0].fLeft, slackMetrics[0].fLeft, 0.1f),
                            "align=%d direction=%d: exact fLeft=%f, with slack fLeft=%f",
                            (int)align, (int)direction,
                            exactMetrics[0].fLeft, slackMetrics[0].fLeft);
        }
    }
}

// updateTextAlign() formats the same lines again.
DEF_TEST_SKIKO(TextIndent_notAccumulatedWhenAlignmentChanges, reporter) {
    ExactFitFixture fixture;
    REQUIRE_FONTS(reporter, fixture)

    const char* text = "Hello World";
    Params params;
    params.indent = 44;
    SkScalar width = fixture.measure(text, params) + params.indent;
    auto paragraph = fixture.build(text, params);
    paragraph->layout(width);
    for (auto [align, expected] : {std::pair{TextAlign::kRight, 0.0f},
                                   std::pair{TextAlign::kLeft, 44.0f},
                                   std::pair{TextAlign::kLeft, 44.0f}}) {
        paragraph->updateTextAlign(align);
        paragraph->layout(width);
        auto metrics = lineMetrics(paragraph.get());
        REPORTER_ASSERT(reporter, metrics.size() == 1);
        REPORTER_ASSERT(reporter, SkScalarNearlyEqual(metrics[0].fLeft, expected, 0.01f),
                        "align=%d: fLeft=%f, expected %f", (int)align, metrics[0].fLeft, expected);
    }
}

DEF_TEST_SKIKO(ExactFitWithoutIndent_keepsLetterSpacingShift, reporter) {
    ExactFitFixture fixture;
    REQUIRE_FONTS(reporter, fixture)

    const char* text = "Hello World";
    Params params;
    params.letterSpacing = -2;
    auto paragraph = fixture.build(text, params);
    paragraph->layout(fixture.measure(text, params));
    auto metrics = lineMetrics(paragraph.get());
    REPORTER_ASSERT(reporter, metrics.size() == 1);
    REPORTER_ASSERT(reporter, SkScalarNearlyEqual(metrics[0].fLeft, -1, 0.01f),
                    "fLeft=%f, expected -1", metrics[0].fLeft);
}

DEF_TEST_SKIKO(ExactFitWithoutIndent_justifyKeepsGaps, reporter) {
    ExactFitFixture fixture;
    REQUIRE_FONTS(reporter, fixture)

    const char* text = "a  b c dddddd";
    Params params;
    SkScalar width = fixture.measure("a  b c", params);
    auto left = fixture.build(text, params);
    left->layout(width);
    params.align = TextAlign::kJustify;
    auto justified = fixture.build(text, params);
    justified->layout(width);
    REPORTER_ASSERT(reporter, lineMetrics(justified.get()).size() >= 2);
    for (unsigned index : {3u, 5u}) {
        SkScalar expected = charLeft(left.get(), index);
        SkScalar actual = charLeft(justified.get(), index);
        REPORTER_ASSERT(reporter, SkScalarNearlyEqual(actual, expected, 0.01f),
                        "char %u: left=%f, expected %f", index, actual, expected);
    }
}

DEF_TEST_SKIKO(TextIndent_ellipsizedLineFitsWithIndent, reporter) {
    ExactFitFixture fixture;
    REQUIRE_FONTS(reporter, fixture)

    const char* text = "Hello World Hello World Hello World Hello World";
    for (auto direction : {TextDirection::kLtr, TextDirection::kRtl}) {
        Params params;
        params.indent = 44;
        params.direction = direction;
        params.align = TextAlign::kStart;
        params.maxLines = 1;
        SkScalar ellipsisWidth = fixture.measure(kEllipsis, params);
        int failures = 0;
        for (int step = 0; step < 300; ++step) {
            SkScalar width = 100 + step * 0.37f;
            auto paragraph = fixture.build(text, params);
            paragraph->layout(width);
            auto metrics = lineMetrics(paragraph.get());
            REPORTER_ASSERT(reporter, metrics.size() == 1 && paragraph->didExceedMaxLines());
            SkScalar left = metrics[0].fLeft;
            SkScalar right = left + metrics[0].fWidth + ellipsisWidth;
            bool ltr = direction == TextDirection::kLtr;
            SkScalar minLeft = ltr ? params.indent : 0;
            SkScalar maxRight = ltr ? width : width - params.indent;
            if (left < minLeft - 0.01f || right > maxRight + 0.01f) {
                if (failures++ == 0) {
                    ERRORF(reporter, "direction=%d width=%f: line spans [%f, %f], expected [%f, %f]",
                           (int)direction, width, left, right, minLeft, maxRight);
                }
            }
        }
        REPORTER_ASSERT(reporter, failures == 0, "direction=%d: %d of 300 widths failed",
                        (int)direction, failures);
    }
}

// A single word takes a shortcut through line breaking, which must also leave room for the indent.
DEF_TEST_SKIKO(TextIndent_singleWordFitsWithIndent, reporter) {
    ExactFitFixture fixture;
    REQUIRE_FONTS(reporter, fixture)

    const char* word = "Supercalifragilistic";
    Params params;
    params.indent = 44;
    SkScalar wordWidth = fixture.measure(word, params);
    for (SkScalar width : {wordWidth + params.indent, wordWidth + 20}) {
        auto paragraph = fixture.build(word, params);
        paragraph->layout(width);
        auto metrics = lineMetrics(paragraph.get());
        REPORTER_ASSERT(reporter, !metrics.empty());
        SkScalar right = metrics[0].fLeft + metrics[0].fWidth;
        REPORTER_ASSERT(reporter,
                        SkScalarNearlyEqual(metrics[0].fLeft, params.indent, 0.01f) &&
                                right <= width + 0.01f,
                        "width=%f: first line spans [%f, %f]", width, metrics[0].fLeft, right);
    }
}

// Justifying a line with no gaps between words aligns it to the indent at the end of the line
DEF_TEST_SKIKO(TextIndent_justifiedRtlLineWithoutGapsEndsAtIndent, reporter) {
    ExactFitFixture fixture;
    REQUIRE_FONTS(reporter, fixture)

    const char* text = "Hello Supercalifragilistic";
    Params params;
    params.indent = 44;
    params.align = TextAlign::kJustify;
    params.direction = TextDirection::kRtl;
    SkScalar width = fixture.measure("Supercalifragilistic", params) + params.indent + 10;
    auto paragraph = fixture.build(text, params);
    paragraph->layout(width);
    auto metrics = lineMetrics(paragraph.get());
    REPORTER_ASSERT(reporter, metrics.size() == 2);
    if (metrics.size() != 2) {
        return;
    }
    SkScalar right = metrics[0].fLeft + metrics[0].fWidth;
    REPORTER_ASSERT(reporter, SkScalarNearlyEqual(right, width - params.indent, 0.01f),
                    "The first line ends at %f, expected %f", right, width - params.indent);
}

// A justified line is shifted by half the letter spacing, like a left aligned one
DEF_TEST_SKIKO(TextIndent_justifiedLineKeepsLetterSpacingShift, reporter) {
    ExactFitFixture fixture;
    REQUIRE_FONTS(reporter, fixture)

    // The first line is justified, the last one isn't
    const char* text = "Hello World Hello";
    Params params;
    params.indent = 44;
    params.letterSpacing = 2;
    params.align = TextAlign::kJustify;
    SkScalar width = fixture.measure("Hello World", params) + params.indent + 10;
    auto paragraph = fixture.build(text, params);
    paragraph->layout(width);
    auto metrics = lineMetrics(paragraph.get());
    REPORTER_ASSERT(reporter, metrics.size() == 2);
    if (metrics.empty()) {
        return;
    }
    REPORTER_ASSERT(reporter, SkScalarNearlyEqual(metrics[0].fLeft, 45, 0.01f),
                    "fLeft=%f, expected 45", metrics[0].fLeft);
}
