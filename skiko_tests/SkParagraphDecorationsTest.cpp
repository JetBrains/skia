#include "SkikoTest.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPoint.h"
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
    auto makeForeground = [&](SkColor4f left, SkColor4f right) {
        const SkColor4f colors[] = {left, left, right, right};
        const float positions[] = {0, 0.5f, 0.5f, 1};
        const SkPoint points[] = {{0, 0}, {2 * kStopX, 0}};
        SkPaint foreground;
        foreground.setShader(SkShaders::LinearGradient(
                points, SkGradient(SkGradient::Colors(colors, positions, SkTileMode::kClamp), {})));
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
    // the underline in a column is exactly the expected color, once unpremultiplied
    auto check = [&](Paragraph* paragraph, SkColor expectedLeft, SkColor expectedRight) {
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

    auto shaded = build(SK_ColorTRANSPARENT);
    check(shaded.get(), SK_ColorRED, SK_ColorGREEN);

    // Updating the foreground updates the decorations too
    shaded->updateForegroundPaint(0, text.size(),
                                  makeForeground(SkColors::kBlue, SkColors::kYellow));
    shaded->markDirty();
    shaded->layout(1000.0f);
    check(shaded.get(), SK_ColorBLUE, SK_ColorYELLOW);

    // A decoration color wins over the shader
    auto colored = build(SK_ColorBLUE);
    check(colored.get(), SK_ColorBLUE, SK_ColorBLUE);
}
