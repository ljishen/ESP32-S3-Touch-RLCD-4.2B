# Design

This document describes the visual rules, layout metrics, motion timings, and built-in screens for the Waveshare ESP32-S3-Touch-RLCD-4.2B (400 × 300 pixels, 1-bit black-and-white reflective LCD, no backlight, 119 ppi).

The interface follows the structure and conventions of current iOS: StandBy, a Home Screen of rounded icons, navigation stacks with large titles, inset grouped lists, sheets, a floating tab bar, Control Center, banners, a live activity pill, and an assistant overlay. It borrows interaction conventions rather than artwork: the fonts are Inter and Noto Sans SC, icons come from Framework7 Icons, and nothing carries Apple's marks or names.

## What one bit changes

- **Depth comes from shape and motion.** There is no translucency. A floating control is a capsule with a 1 px outline over paper, a modal layer dims what is behind it with a 50 % checker tone, and a pressed control inverts.
- **Grey is a texture.** Ordered-dither tones draw hairlines, slider tracks, dimming, and disabled fills, never text. Any character missing from the fonts (outside GB 2312) renders as a small hollow square of its own width.
- **Ink is the accent.** Where iOS uses a tint colour—for a selected tab, a switch that is on, a primary button, or today's date—this system uses solid ink with paper text.
- **Dark appearance is the same frame inverted**, with two exceptions: photographs are drawn pre-inverted so they stay positive, and the dim behind a modal layer removes ink instead of adding it so that it still darkens.
- **Everything moves.** The panel refreshes 32 times a second while anything moves, so transitions are real: screens slide, sheets rise, apps open from their icons, and content follows the finger and settles with a spring.

## Metrics (pixels)

| Element | Value |
|---|---|
| Screen | 400 × 300 |
| Status bar | height 20; time left at x = 14, indicators right, inset 12 |
| Home indicator | 108 × 4 capsule, centred, bottom inset 5; the home swipe may begin in the bottom 32, a long press on the indicator in the bottom 16 |
| Screen margins | 12 left/right |
| Minimum touch target | 36 × 36 |
| Navigation bar | height 36 below the status bar; circular 28 back button at x = 10; centred `headline` title |
| Large title | `largeTitle`, left at x = 14, in the scroll content; the bar title appears when it scrolls away |
| List row | height 40; 14 inset; `body` title; trailing value in `footnote`; chevron 8 |
| Store filter | under the large title: a search field 36 high, 12 from the edges and 4 below the title; 8 below it the category segmented control when the catalog has categories; 8 to the list |
| App row (Store) | height 56; the app's 30 glyph on a 40 radius-10 ink square, 12 to the text; `body` name over a `footnote` line; trailing capsule 28 high and at least 64 wide; the separator above starts under the text |
| App page header (Store) | content 20 from the edges; the app icon as Home draws it (54 squircle) at y = 8, 14 to a `title` name over a `footnote` subtitle and the action, a filled capsule 28 high; facts strip 52 high between `tone(8)` hairlines, three equal cells of a `caption` label over a `headline` value, split by hairlines; each text under a `headline` heading in `body` |
| Preview (Store) | each screenshot 400 × 300 from the top left, a page each; the page dots on a paper capsule with a 1 px outline, dot + 10 high and 8 wider than the dots each side, 12 above the bottom edge; with the bars, a paper band down to y = 56 ruled in ink |
| List section | card inset 12, corner radius 12, 1 px outline; separators are `tone(8)` hairlines inset 14; section gap 14; header and footer in `footnote` |
| Buttons | height 36, capsule; filled = ink with paper `headline`; outlined = 1 px outline; plain = text only |
| Circular button | 28 (bar) or 44 (transport); calculator keys 48, 6 apart |
| Switch | 42 × 24 capsule; knob 20; on = ink fill with paper knob |
| Slider | track 4 high in `tone(6)`, filled part ink, knob 18 outlined paper circle |
| Segmented control | height 30, capsule outline, selected segment an ink capsule inset 2 |
| Tab bar | floating capsule, height 40, bottom inset 14; items of equal width, 64 or what the longest label needs with 6 either side (at most 96), with 20 icon and `caption` label; selected item is an ink capsule |
| Sheet | top corner radius 18, grabber 36 × 4 at 6 from the top, backdrop `tone(8)`; at most 276 high, so its top edge stays 4 below the status bar with the dimmed scene above |
| Text entry | full screen below the status bar (from the top edge in Setup, which has none): Cancel and title bar 36, field, keyboard |
| Alert | 264 wide card, radius 16, centred; buttons 40 high split by hairlines |
| Banner | capsule 320 × 44 at y = 6, icon 24, two lines |
| Exit hint (games) | paper capsule 24 high with a 1 px ink outline, `caption` text, 12 inset, 6 above the home indicator |
| Live activity pill | ink capsule in the status bar, height 18, centred, 8 inset, paper `caption` text and 12 icon |
| App icon | 54 × 54 squircle, ink fill with a 30 paper glyph; label `caption`, 4 below |
| Home grid | pages of 4 columns × 2 rows, column pitch 92, row pitch 84, first icon at (35, 34); page dots at y = 196 to 201; dock at y = 214: 4 icons on a 376 × 68 radius-22 outlined platter |
| Editing (Home) | the grid's icons step a pixel round a small square every 125 ms, each a step on from the one before; Done, a filled capsule 28 high, 12 from the right edge at y = 4, in the status bar's place; a dragged icon held 24 from a side for 600 ms turns the page; an app the store installed has a badge, a paper circle of radius 9 with a 2 px ink ring and a minus, centred 4 in from the icon's top-left corner, its target a 36 square round it |
| All Apps (Home) | a page after the grid's: large title under the status bar, then one card of app rows (as the Store's); the dots and the dock slide down off the screen as it comes in |
| Corner radii | concentric: inner radius = outer radius − inset |

## Motion

| Transition | Motion |
|---|---|
| Push / pop | 320 ms, ease-out cubic; incoming screen slides the full width, outgoing moves a third as far; left-edge swipe scrubs it and settles by velocity |
| Sheet | 360 ms spring (response 0.36, damping 0.86); drag down past 30 % or a 400 px/s flick dismisses |
| App open / close | 300 ms; the app's first frame scales from the icon's rectangle to full screen, Home recedes; closing reverses; the home gesture scrubs it and settles by velocity |
| Control Center | follows the finger from the top edge, 300 ms spring to rest |
| Banner | drops in 300 ms, stays 4 s, lifts out; follows the finger and stays while held, swipe up to dismiss |
| Switch, segmented, tab selection | 180 ms ease-in-out |
| Scroll | 1:1 tracking; momentum with 0.998/ms decay; rubber band past the ends and a spring back |
| Paging (StandBy, Home, Calendar months, Photos viewer) | one rule, `ui/paging.h`: a release over 300 px/s turns the page its way, a flick back across a drag from rest stays, and on StandBy and Home a second flick on moving pages turns another (Calendar and Photos draw one neighbour, so they turn only toward it); otherwise past half a page turns it; rubber band past the first and last page. StandBy and Home handle pages caught in flight as `ScrollView::endDrag` says |
| Press | inverts immediately on touch-down; releases over 80 ms |

Interaction never waits for animation: a new touch during a transition retargets it.

## Screens

### StandBy

StandBy has no status bar. Three pages are swiped horizontally, with page dots that fade after 2 s:

1. **Widgets:** The time sits on the left two thirds in `numeral96` (the largest that fits beside the widgets) with the date above it. A running timer, the next alarm, or now-playing replaces the date line. On the right is a vertical stack of two widgets: weather (icon, temperature, condition, high/low) and indoor climate (temperature and humidity). Tapping a widget opens its app.
2. **Clock:** A full-screen clock face. Swipe vertically to switch between Digital (`numeral120`), Analog (dial with hands, plus a seconds hand while awake), and World (time, date, lunar date).
3. **Photo:** One picture full screen with the time and date in a corner plate.

### Home

Home shows the status bar, horizontally swiped pages of a 4 × 2 icon grid with page dots underneath, and a fixed dock. A newly installed app goes after the last icon. Calendar's icon shows today's date, and Clock's icon shows the current time.

- **Launching and StandBy:** Touching an icon dims it; releasing launches the app with a zoom from its icon on the visible page, or from the middle of the screen when the app is on another page. Closing reverses the zoom. Swiping up from the bottom raises StandBy from below under the finger: releasing past a quarter of the screen or flicking up keeps it open, otherwise it sinks back.
- **Editing:** A long press on any icon (including the dock's) starts editing. The grid's icons wobble, the status bar gives way to Done, and an empty page waits after the last. Dragging an icon from the grid moves it under the finger while other icons make room; holding it at a side turns the page, and letting go keeps the new order. The dock does not change. Apps installed from the store show a removal badge; tapping it asks to remove the app and its saved data (as the Store does), or reports if the store is busy with another operation. Editing ends on Done, a tap between icons, the Home button, the home gesture, or 30 s without a touch even when auto-lock is off (except while the removal confirmation is shown, when icons hold still). Any page left empty is removed.
- **All Apps:** The page after the grid pages lists every app—dock and installed apps included—by name. Chinese names are sorted by pinyin and filed with Latin names under the same initial letter. Tapping a row opens the app.

### Clock

Clock uses a tab bar with three tabs: Alarm, Stopwatch, and Timer.

- **Alarm:** A large-title list of alarm times with switches, plus Edit and `+` in the navigation bar. Tapping `+` or a row opens a full-height sheet with Cancel and Save, hour and minute wheels on the left, label and snooze rows (and Delete) on the right, and the seven repeat days along the bottom.
- **Stopwatch:** No navigation bar. Under a `numeral72` readout and the lap list (best and worst marked), two 44 circular buttons sit on either side of the tab bar: Lap/Reset on the left and Start/Stop on the right.
- **Timer:** No navigation bar. Hour, minute, and second wheels sit above capsules for recent durations; while running, a ring empties around the remaining time and the time it ends. Two 44 circular buttons sit on either side of the tab bar: Cancel on the left and Start/Pause on the right.

### Calendar

Calendar displays a month grid starting on Monday, with the lunar day or festival beneath each number and today in an ink circle. Swipe left or right to change months.

- **Header:** No navigation bar; the header shows the month and year in `title` with a chevron (tapping it opens a sheet with year and month wheels) and an outlined Today capsule on the right.
- **Grid and detail:** Rows are 34 high in a six-week month (22 circle) and 40 or 51 otherwise (24 circle). A detail line under a hairline shows the selected day's lunar date, solar term and festival, and how many days away it is.

### Weather

Weather shows the city and condition, current temperature in `numeral72` with high/low, a horizontally scrolling hourly strip, a 7-day list with range bars, and cards for air quality, humidity, wind, UV, sunrise, and sunset. The city is chosen automatically or picked by search.

### Photos

Photos shows a three-column grid of thumbnails. Tapping opens a photo full screen; from there you can swipe between pictures, tap to toggle the chrome, or set the picture for StandBy.

### Music

Music has a tab bar with Library (songs on the card) and Radio (stations). A mini player sits above the tab bar; tapping it raises Now Playing with the title, artist, scrubber, previous/play/next controls, and volume.

### Home (indoor climate)

Displays current temperature and humidity with a comfort note, followed by day and week charts with min and max values.

### Calculator

Calculator has no navigation bar. The readout is in `numeral48` (`numeral34` when that does not fit), right-aligned 8 above the keypad.

The keypad is five columns by four rows of circular keys:
- Left three columns: digits, decimal point, and backspace.
- Fourth column: the four operators and `=` in ink (the pending operator turns from ink to a heavy outline).
- Fifth column: C/AC, ±, and %.

### Store

#### Catalog list and filtering

The Store screen has a large title, a search field, and—when the catalog sorts its apps into categories—a segmented control with All followed by the categories it uses (Tools, Work, Games, Life, in that order). Below them is a grouped list of the catalog's apps, followed by any installed apps no longer in the store.

- **Search:** Tapping the search field opens full-screen text entry. Entered text filters the visible segment to apps whose Chinese or English name contains it (case-insensitive); apps no longer in the store appear under All alone. A row states when nothing matches, and returning with the field emptied shows every app again.
- **Check Again:** Sits at the bottom of the list, with the failure reason below it if the last attempt failed. While checking, a spinner and Cancel replace Check Again. Until a check succeeds after boot, the list shows only Try Again and the installed apps.

#### App rows

Each row displays the app's icon (outlined until fetched; an app no longer in the store shows its package's icon), its name, a subtitle line (the catalog subtitle, or else version and size; for an app no longer in the store, its installed version or a note that it needs a newer system), and a trailing action capsule:

- Outlined **Get** or **Update** installs the app immediately; both are drawn dotted while another operation is running.
- Filled **Open** launches the app once the app table includes it.
- During download, the capsule becomes a ring filling around a stop square (tapping it cancels); during installation or removal, it shows a spinner.

#### App page

Tapping anywhere else on a row opens the app's page, laid out like the App Store with no bar title:

- **Header:** Icon, name, subtitle, and main action (filled Get, Update, or Open, ring, or spinner, matching the row's capsule). Any install or removal failure for that app, or a note that it needs a newer system, appears under the action.
- **Facts and text:** A three-cell strip showing version, size, and developer (the first part of the id), followed by What's New (with its version beside it) and Description. Both texts load when the page opens ("Loading…" until ready, or an error line if they cannot be loaded).
- **Preview:** Shown when the app has screenshots. Opening a preview shows screenshots full screen, one page each, matching the Photos viewer: bars are hidden until a tap reveals the status and navigation bars (with Back) on a paper band, and another tap hides them. Page dots appear on a paper capsule at the bottom when there are two or more screenshots; each shows a spinner until loaded, or a line saying so when it cannot load.
- **Footer:** Shows the installed version when it differs from the catalog's, and a Remove App button at the bottom that asks for confirmation first.

### Settings

Settings has a large title and a grouped list: Wi-Fi, Sounds, Focus (Do Not Disturb with schedule), Display (appearance, StandBy, auto-lock), Assistant, Weather, Battery, and General (About with Licences, Software Update, Date & Time, Language & Region, Storage, Reset).

A language change takes effect immediately: the active app is rebuilt in the new language in place (Settings stays on Language & Region, and tabbed apps stay on their current tab).

### Control Center

Control Center is a dimmed overlay with round toggle tiles (Wi-Fi, Do Not Disturb, Dark, Low Power), a tall volume slider, now-playing transport controls, and timer and alarm shortcuts.

### Assistant

A plate rises from the bottom showing a live waveform and the transcript while the screen behind stays visible. It dismisses itself when the conversation ends.

### Games (installed apps, level 3)

Level-3 games take the whole screen without a status bar or navigation bar. The home indicator remains at the bottom, and edge gestures go home and back as in any app.

- **Exit guard:** A game may guard its exit. On the first pull up from the bottom—or in from the left when there is a screen to go back to—the system shows "再滑一次退出 / Swipe Again to Exit" (or "再滑一次返回 / Swipe Again to Go Back" from the left) above the home indicator for 2 s. A second pull from the same edge while the hint is visible goes through.
- **Lifecycle:** Leaving the game or covering it with another screen stops its frames, and the status bar returns on the next screen. Without touches, the device locks after the auto-lock interval like any app.

### Setup

On first boot, Setup walks through "你好 / Hello", language selection, Wi-Fi setup, and completion.
