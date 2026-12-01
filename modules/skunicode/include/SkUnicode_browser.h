/*
 * Copyright 2026 Google LLC
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */
#ifndef SkUnicode_browser_DEFINED
#define SkUnicode_browser_DEFINED

#include "include/core/SkRefCnt.h"
#include "modules/skunicode/include/SkUnicode.h"

namespace SkUnicodes::Browser {
// Returns nullptr when the JavaScript host does not provide Intl.Segmenter.
SKUNICODE_API sk_sp<SkUnicode> Make();
}

#endif // SkUnicode_browser_DEFINED
