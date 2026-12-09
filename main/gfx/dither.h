// Turns 8-bit greyscale into 1-bit pictures at run time (the user's photos).
// The built-in pictures are converted offline by tools/gen_photos.py instead.
#pragma once

#include <cstdint>

namespace gfx {

// The panel's paper is a silvery grey, not white, and it has no backlight, so a
// picture reads darker than on a phone. Lifting the mid-tones a little before
// dithering (out = in ^ gamma, gamma < 1) keeps faces and shadows open.
inline constexpr float kPanelGamma = 0.85f;

// Resizes by area averaging: every destination pixel is the mean of the source
// area it covers, so shrinking a 12 MP photo does not alias. The source is
// centre-cropped to the destination's aspect ratio first.
// `src` is srcWidth * srcHeight bytes, `dst` is dstWidth * dstHeight bytes.
void resizeGrey(const uint8_t* src, int srcWidth, int srcHeight, uint8_t* dst, int dstWidth,
                int dstHeight);

// In place: stretches the 1st..99th percentile to full range, then applies gamma.
// A flat image (percentiles equal) only gets the gamma.
void autoLevels(uint8_t* grey, int width, int height, float gamma = kPanelGamma);

// Serpentine Atkinson error diffusion: it spreads 3/4 of the error, which keeps
// highlights and shadows clean and crisp. `grey` is width * height bytes, 0 = black; `out` is in
// Bitmap layout: (width + 7) / 8 bytes per row, MSB = leftmost, 1 = ink. Padding
// bits are written as 0.
void ditherGrey(const uint8_t* grey, int width, int height, uint8_t* out);

}  // namespace gfx
