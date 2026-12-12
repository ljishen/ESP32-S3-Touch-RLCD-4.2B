// Standard motion: the DESIGN.md motion table as constants. Use these names, not
// literals, so the system moves consistently.
#pragma once

#include <cstdint>

#include "ui/animation.h"

namespace ui::motion {

// Push / pop: the incoming screen slides the full width, the outgoing a third.
inline constexpr uint32_t kPushMs = 320;
inline constexpr Curve kPushCurve = Curve::EaseOut;
inline constexpr float kPushParallax = 1.0f / 3.0f;
// A back swipe completes past half way, or when released faster than this (px/s).
inline constexpr float kBackSwipeFlick = 300.0f;
// The shortest settle after a released drag, however fast the flick.
inline constexpr uint32_t kSettleMinMs = 120;

// Sheets rise and settle on a spring; drag down past 30 % or flick to dismiss.
inline constexpr SpringParams kSheetSpring{0.36f, 0.86f};
inline constexpr float kSheetDismissFraction = 0.30f;
inline constexpr float kSheetDismissFlick = 400.0f;  // px/s

inline constexpr uint32_t kAppOpenMs = 300;
inline constexpr Curve kAppOpenCurve = Curve::EaseOut;

inline constexpr SpringParams kControlCenterSpring{0.30f, 0.90f, 0.002f};  // on 0..1

inline constexpr uint32_t kBannerMs = 300;

// Switch, segmented control, tab selection.
inline constexpr uint32_t kSelectMs = 180;
inline constexpr Curve kSelectCurve = Curve::EaseInOut;

// Scrolling: velocity is multiplied by this every millisecond after release.
inline constexpr float kScrollDecayPerMs = 0.998f;
// Return from beyond the ends, and the settle of a paged scroll view.
inline constexpr SpringParams kScrollSpring{0.38f, 1.0f};
// Below this release speed (px/s) a scroll does not coast.
inline constexpr float kScrollMinFlick = 40.0f;
// Fraction of finger travel that content follows beyond its ends, at the limit.
inline constexpr float kRubberBand = 0.55f;
// The scroll indicator stays this long after movement stops, then fades.
inline constexpr uint32_t kIndicatorHoldMs = 500;
inline constexpr uint32_t kIndicatorFadeMs = 160;

// A pressed control inverts at once and releases over this long.
inline constexpr uint32_t kPressReleaseMs = 80;
// Movement beyond this many pixels turns a touch into a drag.
inline constexpr int kTouchSlop = 8;
// A touch held this long without moving is a long press.
inline constexpr uint32_t kLongPressMs = 500;

}  // namespace ui::motion
