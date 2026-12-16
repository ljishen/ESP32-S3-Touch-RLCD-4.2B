// Layout constants of the controls that DESIGN.md's metrics table does not give.
// Kept apart from ui/metrics.h, which mirrors that table.
#pragma once

#include "ui/metrics.h"

namespace ui::metrics {

// A press survives the finger wandering this far outside the control.
inline constexpr int kPressSlop = 12;
// The disabled look: outlines drawn in this tone come out dotted.
inline constexpr int kDisabledTone = 8;

inline constexpr int kButtonPadding = 16;       // text to capsule end
inline constexpr int kButtonIconGap = 6;

inline constexpr int kStepperWidth = 84;
inline constexpr int kStepperHeight = 30;
inline constexpr int kPageDot = 6;
inline constexpr int kPageDotPitch = 12;
inline constexpr int kLevelSliderIconInset = 12;  // icon above the capsule's bottom

// List rows.
inline constexpr int kRowHeightSubtitle = 52;
inline constexpr int kRowIconBox = 26;
inline constexpr int kRowIconRadius = 6;
inline constexpr int kRowIconGap = 10;
inline constexpr int kRowAccessoryGap = 8;
// A row whose icon is an app's 30 px glyph (Row::appIcon), as the Store lists apps.
inline constexpr int kRowHeightApp = 56;
inline constexpr int kRowAppIconBox = 40;
inline constexpr int kRowAppIconRadius = 10;
inline constexpr int kRowAppIconGap = 12;
// Accessory::button: a capsule smaller than a Button's 36, to sit inside a row.
inline constexpr int kRowButtonHeight = 28;
inline constexpr int kRowButtonMinWidth = 64;
inline constexpr int kSectionHeaderGap = 6;     // header or footer text to its card
inline constexpr int kListTopPadding = 8;
inline constexpr int kListBottomPadding = 14;
// A row swiped open rests this far left, showing the delete capsule.
inline constexpr int kRowDeleteWidth = 76;
inline constexpr int kRowDeleteInset = 5;

inline constexpr int kWheelRowHeight = 30;
inline constexpr int kWheelBandRadius = 8;
inline constexpr int kWheelWidth = 60;

// Keyboard: ten 36 px keys at a 40 px pitch fill the 400 px panel.
inline constexpr int kKeyWidth = 36;
inline constexpr int kKeyHeight = 38;
inline constexpr int kKeyGapX = 4;
inline constexpr int kKeyGapY = 6;
inline constexpr int kKeyRadius = 6;
inline constexpr int kKeyboardTopPadding = 7;
// Keeps the bottom row clear of the home indicator.
inline constexpr int kKeyboardBottomPadding = 12;
inline constexpr int kKeyboardHeight =
    kKeyboardTopPadding + 4 * kKeyHeight + 3 * kKeyGapY + kKeyboardBottomPadding;
inline constexpr int kKeyPopupSize = 44;

inline constexpr int kTextFieldHeight = 36;
inline constexpr int kTextFieldRadius = 10;
inline constexpr int kTextFieldInset = 10;
inline constexpr int kSecureDot = 6;
inline constexpr int kSecureDotPitch = 10;

inline constexpr int kTabBarPadding = 2;        // selection capsule to the bar's outline
inline constexpr int kTabLabelInset = 6;        // a label to the ends of its item
inline constexpr int kTabItemMaxWidth = 96;     // four such items still fit the screen
// Room a tab's content must leave at the bottom for the floating bar.
inline constexpr int kTabBarClearance = kTabBarHeight + kTabBarBottomInset + 8;

inline constexpr int kAlertPadding = 16;
inline constexpr int kActionSheetMargin = 12;
inline constexpr int kActionSheetGap = 8;       // options card to the cancel capsule

inline constexpr int kEmptyStateGap = 8;

}  // namespace ui::metrics
