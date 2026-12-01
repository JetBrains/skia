/*
 * Copyright 2026 Google LLC
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */
#include "modules/skunicode/include/SkUnicode_browser.h"

#include "modules/skunicode/src/SkBidiFactory_icu_subset.h"
#include "modules/skunicode/src/SkUnicode_hardcoded.h"
#include "src/core/SkBitmaskEnum.h"

#include <emscripten.h>
extern "C" {
#include <grapheme.h>
}

#include <limits>

namespace {

using BreakType = SkUnicode::BreakType;
using LineBreakType = SkUnicode::LineBreakType;

// Only the locale is NUL terminated. Paragraphs may contain U+0000 and an initial BOM.
EM_JS_DEPS(sk_browser_unicode, "$UTF8ToString,$lengthBytesUTF8");
EM_JS(bool, sk_browser_has_segmenter, (), {
    return typeof Intl !== 'undefined' && typeof Intl['Segmenter'] === 'function';
});

EM_JS(int, sk_browser_segment, (const void* text, int units, int unitSize, const char* locale,
                                const char* kind, bool byteOffsets, int32_t* offsets), {
    const granularity = UTF8ToString(kind);
    const tag = locale ? UTF8ToString(locale).replace(/_/g, '-') : "";
    // Keep at most one segmenter per granularity, even if the caller cycles through locales.
    const cache = sk_browser_segment.cache || (sk_browser_segment.cache = {});
    let entry = cache[granularity];
    if (!entry || entry.tag !== tag) {
        let segmenter;
        try {
            segmenter = new Intl['Segmenter'](tag || undefined, {'granularity': granularity});
        } catch (e) {
            if (!(e instanceof RangeError)) throw e;
            segmenter = new Intl['Segmenter'](undefined, {'granularity': granularity});
        }
        entry = cache[granularity] = {tag, segmenter};
    }
    const decoder = new TextDecoder(unitSize === 1 ? 'utf-8' : 'utf-16le',
                                    {'ignoreBOM': true, 'fatal': true});
    let string;
    try {
        string = decoder.decode(HEAPU8.subarray(text, text + units * unitSize));
    } catch (e) {
        return -1;
    }
    let count = 0;
    let pos = 0;
    for (const part of entry.segmenter['segment'](string)) {
        HEAP32[(offsets >>> 2) + count++] = byteOffsets ? pos : part['index'];
        if (byteOffsets) pos += lengthBytesUTF8(part['segment']);
    }
    HEAP32[(offsets >>> 2) + count++] = byteOffsets ? pos : string.length;
    return count;
});

EM_JS(size_t, sk_browser_upper, (const char* text, size_t bytes, const char* locale,
                                 char* result, size_t capacity), {
    const string = new TextDecoder('utf-8', {'ignoreBOM': true}).decode(
            HEAPU8.subarray(text, text + bytes));
    let upper;
    try {
        const tag = locale ? UTF8ToString(locale).replace(/_/g, '-') : "";
        upper = string.toLocaleUpperCase(tag || undefined);
    } catch (e) {
        if (!(e instanceof RangeError)) throw e;
        upper = string.toLocaleUpperCase();
    }
    const encoded = new TextEncoder().encode(upper);
    if (encoded.length <= capacity) {
        HEAPU8.set(encoded, result);
    }
    return encoded.length;
});

class BrowserBreakIterator final : public SkBreakIterator {
public:
    BrowserBreakIterator(BreakType type, const char* locale) : fType(type), fLocale(locale) {}

    Position first() override { fIndex = 0; return current(); }
    Position current() override { return isDone() ? -1 : fPositions[fIndex]; }
    Position next() override {
        if (!isDone()) {
            ++fIndex;
        }
        return current();
    }
    bool isDone() override { return fIndex >= fPositions.size(); }
    Status status() override {
        return fIndex < fLineStatuses.size() ? fLineStatuses[fIndex] : 0;
    }

    bool setText(const char* text, int units) override {
        return this->setText8(text, units, true);
    }

    // getWords takes UTF-8 text but returns UTF-16 offsets.
    bool setText8(const char* text, int units, bool byteOffsets) {
        if (!this->reset(text, units)) {
            return false;
        }
        if (fType == BreakType::kLines) {
            return this->setLines(text, units, byteOffsets);
        }
        return this->segment(text, units, sizeof(char), byteOffsets);
    }

    bool setText(const char16_t* text, int units) override {
        if (!this->reset(text, units)) {
            return false;
        }
        if (fType == BreakType::kLines) {
            auto utf8 = SkUnicode::convertUtf16ToUtf8(text, units);
            return (units == 0 || !utf8.isEmpty()) &&
                   this->setLines(utf8.c_str(), SkToInt(utf8.size()), false);
        }
        return this->segment(text, units, sizeof(char16_t), false);
    }

    const std::vector<Position>& positions() const { return fPositions; }

private:
    bool reset(const void* text, int units) {
        fPositions.clear();
        fLineStatuses.clear();
        fIndex = 0;
        return units >= 0 && units < std::numeric_limits<int>::max() && (text || units == 0);
    }

    bool segment(const void* text, int units, int unitSize, bool byteOffsets) {
        const char* kind = nullptr;
        switch (fType) {
            case BreakType::kGraphemes: kind = "grapheme"; break;
            case BreakType::kWords:     kind = "word"; break;
            case BreakType::kSentences: kind = "sentence"; break;
            case BreakType::kLines:     SkUNREACHABLE;
        }
        // At most one boundary per input unit plus the end-of-text sentinel.
        fPositions.resize(units + 1);
        int count = sk_browser_segment(text, units, unitSize, fLocale.c_str(), kind,
                                       byteOffsets, fPositions.data());
        if (count < 0) {
            fPositions.clear();
            return false;
        }
        fPositions.resize(count);
        return true;
    }

    bool setLines(const char* text, int units, bool byteOffsets) {
        fPositions.push_back(0);
        fLineStatuses.push_back(static_cast<Status>(LineBreakType::kSoftLineBreak));
        int pos = 0;
        for (int start = 0; start < units;) {
            int length = SkToInt(grapheme_next_line_break_utf8(text + start, units - start));
            SkASSERT(length > 0 && length <= units - start);
            const char* ptr = text + start;
            const char* end = ptr + length;
            SkUnichar last = 0;
            while (ptr < end) {
                last = SkUTF::NextUTF8(&ptr, end);
                if (last < 0) {
                    fPositions.clear();
                    fLineStatuses.clear();
                    return false;
                }
                if (!byteOffsets) {
                    pos += last > 0xffff ? 2 : 1;
                }
            }
            start += length;
            if (byteOffsets) {
                pos = start;
            }
            fPositions.push_back(pos);
            // UAX #14 classes BK, CR, LF and NL. libgrapheme coalesces CRLF.
            bool hard = (last >= '\n' && last <= '\r') || last == 0x85 ||
                        last == 0x2028 || last == 0x2029;
            fLineStatuses.push_back(static_cast<Status>(hard ? LineBreakType::kHardLineBreak
                                                             : LineBreakType::kSoftLineBreak));
        }
        return true;
    }

    BreakType fType;
    SkString fLocale;
    std::vector<Position> fPositions;
    std::vector<Status> fLineStatuses;
    size_t fIndex = 0;
};

class BrowserUnicode final : public SkUnicodeHardCodedCharProperties {
public:
    std::unique_ptr<SkBreakIterator> makeBreakIterator(const char* locale, BreakType type) override {
        return std::make_unique<BrowserBreakIterator>(type, locale);
    }
    std::unique_ptr<SkBreakIterator> makeBreakIterator(BreakType type) override {
        return this->makeBreakIterator(nullptr, type);
    }
    bool getWords(const char* text, int units, const char* locale,
                  std::vector<Position>* out) override {
        return boundaries(text, units, BreakType::kWords, locale, false, out);
    }
    bool getUtf8Words(const char* text, int units, const char* locale,
                      std::vector<Position>* out) override {
        return boundaries(text, units, BreakType::kWords, locale, true, out);
    }
    bool getSentences(const char* text, int units, const char* locale,
                      std::vector<Position>* out) override {
        return boundaries(text, units, BreakType::kSentences, locale, true, out);
    }
    bool computeCodeUnitFlags(char* text, int units, bool replaceTabs,
                              skia_private::TArray<CodeUnitFlags, true>* flags) override {
        return this->computeFlags(text, units, replaceTabs, flags);
    }
    bool computeCodeUnitFlags(char16_t* text, int units, bool replaceTabs,
                              skia_private::TArray<CodeUnitFlags, true>* flags) override {
        return this->computeFlags(text, units, replaceTabs, flags);
    }
    SkString toUpper(const SkString& str) override { return this->toUpper(str, nullptr); }
    SkString toUpper(const SkString& str, const char* locale) override {
        if (str.isEmpty()) {
            return {};
        }
        SkString result(str.size());
        size_t bytes = sk_browser_upper(str.c_str(), str.size(), locale, result.data(), result.size());
        bool needsMoreSpace = bytes > result.size();
        result.resize(bytes);
        if (needsMoreSpace) {
            sk_browser_upper(str.c_str(), str.size(), locale, result.data(), result.size());
        }
        return result;
    }

    std::unique_ptr<SkBidiIterator> makeBidiIterator(const uint16_t* text, int units,
                                                     SkBidiIterator::Direction dir) override {
        return fBidi->MakeIterator(text, units, dir);
    }
    std::unique_ptr<SkBidiIterator> makeBidiIterator(const char* text, int units,
                                                     SkBidiIterator::Direction dir) override {
        return fBidi->MakeIterator(text, units, dir);
    }
    bool getBidiRegions(const char* text, int units, TextDirection dir,
                        std::vector<BidiRegion>* out) override {
        return fBidi->ExtractBidi(text, units, dir, out);
    }
    void reorderVisual(const BidiLevel levels[], int count, int32_t order[]) override {
        if (count > 0) {
            fBidi->bidi_reorderVisual(levels, count, order);
        }
    }

private:
    static bool boundaries(const char* text, int units, BreakType type, const char* locale,
                           bool byteOffsets, std::vector<Position>* out) {
        BrowserBreakIterator iter(type, locale);
        if (!iter.setText8(text, units, byteOffsets)) {
            return false;
        }
        out->assign(iter.positions().begin(), iter.positions().end());
        return true;
    }

    template <typename Char>
    bool computeFlags(Char* text, int units, bool replaceTabs,
                      skia_private::TArray<CodeUnitFlags, true>* flags) {
        flags->clear();
        BrowserBreakIterator graphemes(BreakType::kGraphemes, nullptr);
        BrowserBreakIterator lines(BreakType::kLines, nullptr);
        if (!graphemes.setText(text, units) || !lines.setText(text, units)) {
            return false;
        }
        flags->push_back_n(units + 1, kNoCodeUnitFlag);
        for (int pos : graphemes.positions()) {
            (*flags)[pos] |= kGraphemeStart;
        }
        for (int pos = lines.first(); !lines.isDone(); pos = lines.next()) {
            (*flags)[pos] |= kSoftLineBreakBefore;
            if (lines.status() == static_cast<int>(LineBreakType::kHardLineBreak)) {
                (*flags)[pos] |= kHardLineBreakBefore;
            }
        }
        if (units) {
            this->forEachCodepoint(text, units, [&](SkUnichar cp, int start, int end, auto...) {
                if (replaceTabs && this->isTabulation(cp)) {
                    (*flags)[start] |= kTabulation;
                    cp = ' ';
                    text[start] = ' ';
                }
                CodeUnitFlags mask = kNoCodeUnitFlag;
                if (this->isSpace(cp))       { mask |= kPartOfIntraWordBreak; }
                if (this->isWhitespace(cp))  { mask |= kPartOfWhiteSpaceBreak; }
                if (this->isControl(cp))     { mask |= kControl; }
                if (this->isIdeographic(cp)) { mask |= kIdeographic; }
                for (int i = start; i < end; ++i) {
                    (*flags)[i] |= mask;
                }
            });
        }
        return true;
    }

    sk_sp<SkBidiSubsetFactory> fBidi = sk_make_sp<SkBidiSubsetFactory>();
};

}  // namespace

namespace SkUnicodes::Browser {
sk_sp<SkUnicode> Make() {
    return sk_browser_has_segmenter() ? sk_make_sp<BrowserUnicode>() : nullptr;
}
}  // namespace SkUnicodes::Browser
