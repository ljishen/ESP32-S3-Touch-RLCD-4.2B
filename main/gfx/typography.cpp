#include "gfx/typography.h"

#include "gfx/assets/fonts.h"

namespace gfx::type {

using namespace gfx::face;

// caption and largeTitle carry only the Chinese the sources use; a song, a city or a
// network name may hold any character, which then comes from the nearest full face.
constinit const Font caption = {{&interMedium12, &notoSansScRegular12, &notoSansScRegular14}, kCaptionLineHeight,
                                kCaptionAscent};
constinit const Font footnote = {{&interRegular14, &notoSansScRegular14}, kFootnoteLineHeight, kFootnoteAscent};
constinit const Font body = {{&interRegular16, &notoSansScRegular16}, kBodyLineHeight, kBodyAscent};
constinit const Font headline = {{&interBold16, &notoSansScBold16}, kHeadlineLineHeight, kHeadlineAscent};
constinit const Font title = {{&interDisplayBold20, &notoSansScBold20}, kTitleLineHeight, kTitleAscent};
constinit const Font largeTitle = {{&interDisplayBold26, &notoSansScBold26, &notoSansScBold20}, kLargeTitleLineHeight,
                                   kLargeTitleAscent};

constinit const Font numeral34 = {{&interDisplaySemiBold34Numerals, nullptr}, kNumeral34LineHeight, kNumeral34Ascent};
constinit const Font numeral48 = {{&interDisplaySemiBold48Numerals, nullptr}, kNumeral48LineHeight, kNumeral48Ascent};
constinit const Font numeral72 = {{&interDisplaySemiBold72Numerals, nullptr}, kNumeral72LineHeight, kNumeral72Ascent};
constinit const Font numeral96 = {{&interDisplayBold96Numerals, nullptr}, kNumeral96LineHeight, kNumeral96Ascent};
constinit const Font numeral120 = {{&interDisplayBold120Numerals, nullptr}, kNumeral120LineHeight, kNumeral120Ascent};

}  // namespace gfx::type
