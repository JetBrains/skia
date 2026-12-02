#include "SkikoTest.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPoint.h"
#include "include/core/SkRect.h"
#include "include/core/SkScalar.h"
#include "include/core/SkShader.h"
#include "include/effects/SkGradient.h"
#include "modules/skparagraph/include/DartTypes.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Metrics.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphStyle.h"
#include "modules/skparagraph/include/TextStyle.h"
#include "modules/skparagraph/src/ParagraphBuilderImpl.h"
#include "modules/skshaper/utils/FactoryHelpers.h"
#include "modules/skunicode/include/SkUnicode.h"
#include "tools/fonts/FontToolUtils.h"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using namespace skia::textlayout;

// Without a decoration color, decorations must be painted with the shader of the text, lined up
// with the text wherever the paragraph is painted
DEF_TEST_SKIKO(paragraphDecorations_useForegroundShader, reporter) {
    auto fontCollection = sk_make_sp<FontCollection>();
    fontCollection->setDefaultFontManager(ToolUtils::TestFontMgr());
    auto factory = SkShapers::BestAvailable();
    sk_sp<SkUnicode> unicode = sk_ref_sp<SkUnicode>(factory->getUnicode());

    // No descenders, so only the underline is painted below the baseline
    const std::string text = "Hello";
    // One color left of kStopX and another right of it, in the coordinates of the canvas
    constexpr int kStopX = 100;
    auto makeForeground = [&](SkColor4f left, SkColor4f right, U8CPU alpha = 0xFF) {
        const SkColor4f colors[] = {left, left, right, right};
        const float positions[] = {0, 0.5f, 0.5f, 1};
        const SkPoint points[] = {{0, 0}, {2 * kStopX, 0}};
        SkPaint foreground;
        foreground.setShader(SkShaders::LinearGradient(
                points, SkGradient(SkGradient::Colors(colors, positions, SkTileMode::kClamp), {})));
        foreground.setAlpha(alpha);
        return foreground;
    };

    auto build = [&](SkColor decorationColor) {
        ParagraphStyle paragraphStyle;
        TextStyle textStyle;
        textStyle.setFontSize(50.0f);
        textStyle.setForegroundPaint(makeForeground(SkColors::kRed, SkColors::kGreen));
        textStyle.setDecoration(TextDecoration::kUnderline);
        textStyle.setDecorationStyle(TextDecorationStyle::kSolid);
        textStyle.setDecorationThicknessMultiplier(3.0f);
        textStyle.setDecorationColor(decorationColor);

        ParagraphBuilderImpl builder(paragraphStyle, fontCollection, unicode);
        builder.pushStyle(textStyle);
        builder.addText(text.c_str());
        builder.pop();
        auto paragraph = builder.Build();
        paragraph->layout(1000.0f);
        return paragraph;
    };

    // The canvas is transparent and antialiasing only changes alpha, so every painted pixel of
    // the underline in a column is exactly the expected color, once unpremultiplied, and the
    // fully covered ones are exactly the expected alpha
    auto check = [&](Paragraph* paragraph,
                     SkColor expectedLeft,
                     SkColor expectedRight,
                     U8CPU expectedAlpha = 0xFF) {
        std::vector<LineMetrics> metrics;
        paragraph->getLineMetrics(metrics);
        REPORTER_ASSERT(reporter, metrics.size() == 1);
        REPORTER_ASSERT(reporter, paragraph->getMaxIntrinsicWidth() > kStopX);
        if (metrics.size() != 1) {
            return;
        }

        constexpr SkPoint kOrigin = {30, 20};
        SkBitmap bitmap;
        bitmap.allocN32Pixels(300, 150);
        bitmap.eraseColor(SK_ColorTRANSPARENT);
        SkCanvas canvas(bitmap);
        paragraph->paint(&canvas, kOrigin.fX, kOrigin.fY);

        int top = SkScalarCeilToInt(kOrigin.fY + metrics[0].fBaseline) + 2;
        for (auto [x, expected] : {std::pair{kStopX - 8, expectedLeft},
                                   std::pair{kStopX + 8, expectedRight}}) {
            int painted = 0;
            U8CPU maxAlpha = 0;
            for (int y = top; y < bitmap.height(); ++y) {
                SkColor color = bitmap.getColor(x, y);
                if (SkColorGetA(color) == 0) {
                    continue;
                }
                ++painted;
                maxAlpha = std::max(maxAlpha, SkColorGetA(color));
                REPORTER_ASSERT(reporter,
                                SkColorSetA(color, 0xFF) == expected,
                                "x=%d y=%d expected=%08x got=%08x", x, y, expected, color);
            }
            REPORTER_ASSERT(reporter, painted > 0, "x=%d: no underline", x);
            REPORTER_ASSERT(reporter, maxAlpha == expectedAlpha,
                            "x=%d expected alpha=%02x got=%02x", x, expectedAlpha, maxAlpha);
        }
    };

    auto shaded = build(SK_ColorTRANSPARENT);
    check(shaded.get(), SK_ColorRED, SK_ColorGREEN);

    // Updating the foreground updates the decorations too
    shaded->updateForegroundPaint(0, text.size(),
                                  makeForeground(SkColors::kBlue, SkColors::kYellow));
    shaded->markDirty();
    shaded->layout(1000.0f);
    check(shaded.get(), SK_ColorBLUE, SK_ColorYELLOW);

    // The alpha of the foreground applies to the decorations, as it does to the text
    shaded->updateForegroundPaint(0, text.size(),
                                  makeForeground(SkColors::kRed, SkColors::kGreen, 0x80));
    shaded->markDirty();
    shaded->layout(1000.0f);
    check(shaded.get(), SK_ColorRED, SK_ColorGREEN, 0x80);

    // A decoration color wins over the shader
    auto colored = build(SK_ColorBLUE);
    check(colored.get(), SK_ColorBLUE, SK_ColorBLUE);
}

// Adjacent spans that differ only in how the text is painted must each paint their decorations
// like their own text, even though their decorations are otherwise the same
DEF_TEST_SKIKO(paragraphDecorations_adjacentSpansUseTheirOwnForeground, reporter) {
    auto fontCollection = sk_make_sp<FontCollection>();
    fontCollection->setDefaultFontManager(ToolUtils::TestFontMgr());
    auto factory = SkShapers::BestAvailable();
    sk_sp<SkUnicode> unicode = sk_ref_sp<SkUnicode>(factory->getUnicode());

    // No descenders, so only the underline is painted below the baseline
    const std::string first = "Hello";
    const std::string second = "World";

    auto shaderForeground = [](SkColor4f color) {
        const SkColor4f colors[] = {color, color};
        const SkPoint points[] = {{0, 0}, {100, 0}};
        SkPaint foreground;
        foreground.setShader(SkShaders::LinearGradient(
                points, SkGradient(SkGradient::Colors(colors, SkTileMode::kClamp), {})));
        return foreground;
    };

    auto check = [&](const std::function<void(TextStyle&, bool second)>& setForeground,
                     SkColor expectedFirst,
                     SkColor expectedSecond) {
        ParagraphStyle paragraphStyle;
        ParagraphBuilderImpl builder(paragraphStyle, fontCollection, unicode);
        for (bool isSecond : {false, true}) {
            TextStyle textStyle;
            textStyle.setFontSize(50.0f);
            textStyle.setDecoration(TextDecoration::kUnderline);
            textStyle.setDecorationStyle(TextDecorationStyle::kSolid);
            textStyle.setDecorationThicknessMultiplier(3.0f);
            setForeground(textStyle, isSecond);
            builder.pushStyle(textStyle);
            builder.addText((isSecond ? second : first).c_str());
            builder.pop();
        }
        auto paragraph = builder.Build();
        paragraph->layout(1000.0f);

        std::vector<LineMetrics> metrics;
        paragraph->getLineMetrics(metrics);
        auto firstRects = paragraph->getRectsForRange(
                0, first.size(), RectHeightStyle::kTight, RectWidthStyle::kTight);
        REPORTER_ASSERT(reporter, metrics.size() == 1);
        REPORTER_ASSERT(reporter, firstRects.size() == 1);
        if (metrics.size() != 1 || firstRects.size() != 1) {
            return;
        }

        SkBitmap bitmap;
        bitmap.allocN32Pixels(400, 150);
        bitmap.eraseColor(SK_ColorTRANSPARENT);
        SkCanvas canvas(bitmap);
        paragraph->paint(&canvas, 0, 0);

        // The canvas is transparent and antialiasing only changes alpha, so every painted pixel of
        // the underline in a column is exactly the expected color, once unpremultiplied
        int boundary = SkScalarRoundToInt(firstRects[0].rect.right());
        int top = SkScalarCeilToInt(metrics[0].fBaseline) + 2;
        for (auto [x, expected] : {std::pair{boundary - 8, expectedFirst},
                                   std::pair{boundary + 8, expectedSecond}}) {
            int painted = 0;
            for (int y = top; y < bitmap.height(); ++y) {
                SkColor color = bitmap.getColor(x, y);
                if (SkColorGetA(color) == 0) {
                    continue;
                }
                ++painted;
                REPORTER_ASSERT(reporter,
                                SkColorSetA(color, 0xFF) == expected,
                                "x=%d y=%d expected=%08x got=%08x", x, y, expected, color);
            }
            REPORTER_ASSERT(reporter, painted > 0, "x=%d: no underline", x);
        }
    };

    // Foreground paints with different shaders
    check([&](TextStyle& style, bool second) {
              style.setForegroundPaint(shaderForeground(second ? SkColors::kGreen : SkColors::kRed));
          },
          SK_ColorRED, SK_ColorGREEN);

    // Different colors and no foreground paint
    check([](TextStyle& style, bool second) {
              style.setColor(second ? SK_ColorGREEN : SK_ColorRED);
          },
          SK_ColorRED, SK_ColorGREEN);
}

// Style blocks are merged for painting decorations when their decorations would be painted the
// same, which depends on the foreground only when the decorations have no color of their own
DEF_TEST_SKIKO(paragraphDecorations_mergedOnlyWhenPaintedTheSame, reporter) {
    auto style = [](TextDecoration decoration, SkColor decorationColor, SkColor color) {
        TextStyle textStyle;
        textStyle.setColor(color);
        textStyle.setDecoration(decoration);
        textStyle.setDecorationColor(decorationColor);
        return textStyle;
    };
    auto match = [](const TextStyle& a, const TextStyle& b) {
        return a.matchOneAttribute(StyleType::kDecorations, b);
    };

    // Nothing to paint, so the foregrounds don't matter
    REPORTER_ASSERT(reporter,
                    match(style(TextDecoration::kNoDecoration, SK_ColorTRANSPARENT, SK_ColorRED),
                          style(TextDecoration::kNoDecoration, SK_ColorTRANSPARENT, SK_ColorGREEN)));

    // Painted like the text, which differs
    REPORTER_ASSERT(reporter,
                    !match(style(TextDecoration::kUnderline, SK_ColorTRANSPARENT, SK_ColorRED),
                           style(TextDecoration::kUnderline, SK_ColorTRANSPARENT, SK_ColorGREEN)));

    // Painted like the text, which is the same
    REPORTER_ASSERT(reporter,
                    match(style(TextDecoration::kUnderline, SK_ColorTRANSPARENT, SK_ColorRED),
                          style(TextDecoration::kUnderline, SK_ColorTRANSPARENT, SK_ColorRED)));

    // Painted with their own color, so the foregrounds don't matter
    REPORTER_ASSERT(reporter,
                    match(style(TextDecoration::kUnderline, SK_ColorBLUE, SK_ColorRED),
                          style(TextDecoration::kUnderline, SK_ColorBLUE, SK_ColorGREEN)));

    // Different decorations
    REPORTER_ASSERT(reporter,
                    !match(style(TextDecoration::kUnderline, SK_ColorBLUE, SK_ColorRED),
                           style(TextDecoration::kLineThrough, SK_ColorBLUE, SK_ColorRED)));
}

// Decorations must line up with the shader of the text whatever their type, style and mode, on
// every line, with a baseline shift, under a transformed canvas, and with a shader that has a local
// matrix of its own
DEF_TEST_SKIKO(paragraphDecorations_lineUpWithTheForegroundShader, reporter) {
    auto fontCollection = sk_make_sp<FontCollection>();
    fontCollection->setDefaultFontManager(ToolUtils::TestFontMgr());
    auto factory = SkShapers::BestAvailable();
    sk_sp<SkUnicode> unicode = sk_ref_sp<SkUnicode>(factory->getUnicode());

    // Changes color quickly in both directions, so that any misalignment changes the color
    SkPaint foreground;
    {
        const SkColor4f colors[] = {SkColors::kRed, SkColors::kBlue};
        const SkPoint points[] = {{0, 0}, {40, 40}};
        SkMatrix localMatrix = SkMatrix::RotateDeg(30, {50, 20});
        localMatrix.postTranslate(7, 11);
        foreground.setShader(SkShaders::LinearGradient(
                points,
                SkGradient(SkGradient::Colors(colors, SkTileMode::kMirror), {}),
                &localMatrix));
    }

    for (TextDecoration type : {TextDecoration::kUnderline,
                                TextDecoration::kOverline,
                                TextDecoration::kLineThrough}) {
        for (TextDecorationStyle style : {TextDecorationStyle::kSolid,
                                          TextDecorationStyle::kDouble,
                                          TextDecorationStyle::kDotted,
                                          TextDecorationStyle::kDashed,
                                          TextDecorationStyle::kWavy}) {
            for (TextDecorationMode mode : {TextDecorationMode::kGaps,
                                            TextDecorationMode::kThrough}) {
                for (bool transformCanvas : {false, true}) {
                    ParagraphStyle paragraphStyle;
                    ParagraphBuilderImpl builder(paragraphStyle, fontCollection, unicode);
                    // Wraps, so that later lines don't start at the start of their run
                    for (auto [spanText, baselineShift] :
                         {std::pair{"Hello World jumpy ", 0.0f},
                          std::pair{"Quick brown fox jumps over gypsy", 6.0f}}) {
                        TextStyle textStyle;
                        textStyle.setFontSize(30.0f);
                        textStyle.setForegroundPaint(foreground);
                        textStyle.setDecoration(type);
                        textStyle.setDecorationStyle(style);
                        textStyle.setDecorationMode(mode);
                        textStyle.setDecorationThicknessMultiplier(2.0f);
                        textStyle.setBaselineShift(baselineShift);
                        builder.pushStyle(textStyle);
                        builder.addText(spanText);
                        builder.pop();
                    }
                    auto paragraph = builder.Build();
                    paragraph->layout(260.0f);
                    REPORTER_ASSERT(reporter, paragraph->lineNumber() > 1);

                    auto prepare = [&](SkCanvas& canvas) {
                        if (transformCanvas) {
                            canvas.translate(5, 3);
                            canvas.scale(1.25f, 1.25f);
                        }
                    };
                    SkBitmap bitmap;
                    bitmap.allocN32Pixels(420, 320);
                    bitmap.eraseColor(SK_ColorTRANSPARENT);
                    // What the shader paints at every pixel
                    SkBitmap expected;
                    expected.allocN32Pixels(420, 320);
                    {
                        SkCanvas canvas(bitmap);
                        prepare(canvas);
                        paragraph->paint(&canvas, 17, 23);
                        SkCanvas expectedCanvas(expected);
                        prepare(expectedCanvas);
                        expectedCanvas.drawPaint(foreground);
                    }

                    // Glyphs and decorations alike. Antialiased edges are skipped, because
                    // unpremultiplying them is imprecise
                    int painted = 0;
                    int mismatched = 0;
                    SkIPoint firstMismatch = {-1, -1};
                    for (int y = 0; y < bitmap.height(); ++y) {
                        for (int x = 0; x < bitmap.width(); ++x) {
                            SkColor color = bitmap.getColor(x, y);
                            if (SkColorGetA(color) < 0xA0) {
                                continue;
                            }
                            ++painted;
                            SkColor expectedColor = expected.getColor(x, y);
                            int difference = std::abs((int)SkColorGetR(color) -
                                                      (int)SkColorGetR(expectedColor)) +
                                             std::abs((int)SkColorGetB(color) -
                                                      (int)SkColorGetB(expectedColor));
                            if (difference > 12 && mismatched++ == 0) {
                                firstMismatch = {x, y};
                            }
                        }
                    }
                    REPORTER_ASSERT(reporter, painted > 0);
                    REPORTER_ASSERT(reporter,
                                    mismatched == 0,
                                    "type=%d style=%d mode=%d transformed=%d: %d of %d pixels "
                                    "mismatched, the first at (%d, %d)",
                                    (int)type, (int)style, (int)mode, transformCanvas,
                                    mismatched, painted, firstMismatch.fX, firstMismatch.fY);
                }
            }
        }
    }
}
