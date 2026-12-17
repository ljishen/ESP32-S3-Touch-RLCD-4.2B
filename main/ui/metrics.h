// Layout constants: the DESIGN.md metrics table, in pixels.
#pragma once

namespace ui::metrics {

inline constexpr int kScreenWidth = 400;
inline constexpr int kScreenHeight = 300;

inline constexpr int kStatusBarHeight = 20;
inline constexpr int kStatusBarTimeX = 14;
inline constexpr int kStatusBarRightInset = 12;

inline constexpr int kHomeIndicatorWidth = 108;
inline constexpr int kHomeIndicatorHeight = 4;
inline constexpr int kHomeIndicatorBottomInset = 5;
inline constexpr int kBottomGestureZone = 16;
// Touches that begin this close to the left edge may become the Back swipe.
inline constexpr int kEdgeGestureZone = 16;

inline constexpr int kScreenMargin = 12;
inline constexpr int kMinTouchTarget = 36;

inline constexpr int kNavBarHeight = 36;
inline constexpr int kNavBackButtonX = 10;
inline constexpr int kNavButtonSize = 28;      // circular bar buttons
inline constexpr int kNavItemGap = 6;          // between right bar items
inline constexpr int kLargeTitleX = 14;
// Height the large title occupies at the top of the scroll content.
inline constexpr int kLargeTitleHeight = 40;
inline constexpr int kLargeTitleTop = 3;  // its line box, down from the top of that space

inline constexpr int kRowHeight = 40;
inline constexpr int kRowInset = 14;
inline constexpr int kChevronSize = 8;
inline constexpr int kSectionInset = 12;
inline constexpr int kSectionRadius = 12;
inline constexpr int kSectionGap = 14;
inline constexpr int kHairlineTone = 8;

inline constexpr int kButtonHeight = 36;
inline constexpr int kCircleButtonBar = 28;
inline constexpr int kCircleButtonLarge = 44;
inline constexpr int kCircleButtonCalculator = 48;

inline constexpr int kSwitchWidth = 42;
inline constexpr int kSwitchHeight = 24;
inline constexpr int kSwitchKnob = 20;

inline constexpr int kSliderTrack = 4;
inline constexpr int kSliderTrackTone = 6;
inline constexpr int kSliderKnob = 18;

inline constexpr int kSegmentedHeight = 30;
inline constexpr int kSegmentedInset = 2;

inline constexpr int kTabBarHeight = 40;
inline constexpr int kTabBarBottomInset = 14;
inline constexpr int kTabItemWidth = 64;

inline constexpr int kSheetRadius = 18;
inline constexpr int kGrabberWidth = 36;
inline constexpr int kGrabberHeight = 4;
inline constexpr int kGrabberTop = 6;
// Sheet content starts below the grabber.
inline constexpr int kSheetHeaderHeight = 16;
// The tallest sheet: its top edge stays clear of the status bar (and the live
// activity pill in it), with the dimmed scene showing above.
inline constexpr int kSheetTopGap = 4;
inline constexpr int kSheetMaxHeight = kScreenHeight - kStatusBarHeight - kSheetTopGap;
inline constexpr int kBackdropTone = 8;

inline constexpr int kAlertWidth = 264;
inline constexpr int kAlertRadius = 16;
inline constexpr int kAlertButtonHeight = 40;

inline constexpr int kBannerWidth = 320;
inline constexpr int kBannerHeight = 44;
inline constexpr int kBannerY = 6;
inline constexpr int kBannerIcon = 24;

inline constexpr int kLivePillHeight = 18;
inline constexpr int kLivePillInset = 8;
inline constexpr int kLivePillIcon = 12;

inline constexpr int kAppIconSize = 54;
inline constexpr int kAppLabelGap = 4;
inline constexpr int kHomeColumnPitch = 92;
inline constexpr int kHomeRowPitch = 84;
inline constexpr int kHomeFirstX = 35;
inline constexpr int kHomeFirstY = 34;
inline constexpr int kHomeDotsY = 194;  // the page dots' band, between the grid's labels and the dock
inline constexpr int kDockY = 214;
inline constexpr int kDockWidth = 376;
inline constexpr int kDockHeight = 68;
inline constexpr int kDockRadius = 22;

// Scroll indicator: a thin capsule along the trailing edge.
inline constexpr int kIndicatorThickness = 3;
inline constexpr int kIndicatorInset = 2;
inline constexpr int kIndicatorMinLength = 18;
// Pull-to-refresh: release beyond this much overscroll to trigger.
inline constexpr int kRefreshThreshold = 52;
inline constexpr int kRefreshSpinnerSize = 20;

// Concentric corners: the radius of a shape inset inside a rounded one.
constexpr int innerRadius(int outerRadius, int inset) {
    return outerRadius > inset ? outerRadius - inset : 0;
}

}  // namespace ui::metrics
