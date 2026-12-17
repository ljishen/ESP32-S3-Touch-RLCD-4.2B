# Design

The interface follows the structure and manners of current iOS: StandBy, a Home Screen of rounded icons, navigation stacks with large titles, inset grouped lists, sheets, a floating tab bar, Control Center, banners, a live activity pill, and an assistant that appears over whatever is on screen. It is redrawn for a panel that has two colours, no backlight, and 119 pixels per inch.

It borrows conventions, not artwork. Type is Inter and Noto Sans SC, icons are Framework7 Icons, and nothing carries Apple's marks or names.

## What one bit changes

- **Depth comes from shape and motion.** There is no translucency: a floating control is a capsule with a 1 px outline over paper; a modal layer dims what is behind it with a 50 % checker tone; a pressed control inverts.
- **Grey is a texture.** Ordered-dither tones draw hairlines, slider tracks, dimming and disabled fills, but never text. A character no face has (outside GB 2312) is a small hollow square of its own width.
- **Ink is the accent.** Where iOS uses a tint colour (a selected tab, a switch that is on, a primary button, today's date) this system uses solid ink with paper text.
- **Dark appearance is the same frame inverted**, except photographs, which are drawn pre-inverted so they stay positive, and the dim behind a modal layer, which takes ink away instead of adding it so that it darkens there too.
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

**StandBy.** No status bar. Three pages, swiped horizontally, with page dots that fade after 2 s:

1. *Widgets*: the time in `numeral96` (the largest that fits beside the widgets) on the left two thirds with the date above it; on the right a vertical stack of two widgets (weather: icon, temperature, condition, high/low; indoor: temperature and humidity). Tapping a widget opens its app. A running timer, the next alarm or now-playing replaces the date line.
2. *Clock*: a full-screen face. Swipe vertically to change: Digital (`numeral120`), Analog (dial with hands and a seconds hand while awake), World (time, date, lunar date).
3. *Photo*: one picture full screen with the time and date in a corner plate.

**Home.** Status bar, pages of a 4 × 2 grid swiped horizontally with page dots under them, a fixed dock. A newly installed app goes after the last icon. A long press on an icon (the dock's too) starts editing: the grid's icons wobble, the status bar gives way to Done, and an empty page waits after the last. An icon dragged from the grid follows the finger while the others make room, and held at a side it turns the page; let go, it stays there, and the order is kept. The dock does not change. An app the store installed has a badge; a tap on it asks to remove the app and what it saved, as the Store does, and says so when the store is busy with something else. Done, a tap between the icons, the Home button or the home gesture ends editing, and so do 30 s without a touch, even with auto-lock off (not while it asks to remove an app; the icons hold still then); a page left empty goes. The last page is All Apps: every app, the dock's and the installed ones included, in a list by name; Chinese names by pinyin, filed with the Latin names under the same initial letter. A tap opens the app. Opening and closing zoom from the icon on the page showing, or from the middle of the screen when the app is on another page. Calendar's icon shows today's date; Clock's icon shows the current time. Touching an icon dims it; releasing launches with the zoom. Swipe up from the bottom raises StandBy from below, under the finger: let go past a quarter of the screen or with a flick up to stay on it, otherwise it sinks back.

**Clock.** Tab bar: Alarm, Stopwatch, Timer. Alarms are a large-title list of times with switches, with Edit and `+` in the bar; `+` or a row opens a full-height sheet: Cancel and Save, hour and minute wheels on the left, label and snooze rows (and Delete) on the right, the seven repeat days along the bottom. Stopwatch and Timer have no navigation bar, and their two 44 circular buttons sit either side of the tab bar: Lap/Reset left and Start/Stop right under a `numeral72` readout and the lap list (best and worst marked); Cancel left and Start/Pause right under hour, minute and second wheels with capsules for recent durations, then a ring that empties around the remaining time and the time it ends.

**Calendar.** Month grid, Monday first, lunar day or festival beneath each number, today in an ink circle. No navigation bar: the header is the month and year in `title` with a chevron, which opens a sheet of year and month wheels, and an outlined Today capsule on the right. Swipe left/right for months. Rows are 34 high in a six-week month (22 circle) and 40 or 51 otherwise (24 circle). A detail line under a hairline shows the selected day's lunar date, solar term and festival, and how many days away it is.

**Weather.** City and condition, the temperature in `numeral72`, high/low; an hourly strip that scrolls sideways; a 7-day list with range bars; cards for air quality, humidity, wind, UV, sunrise and sunset. The city is automatic or picked by search.

**Photos.** A three-column grid of thumbnails; tap for full screen, swipe between, tap to toggle chrome, an action to use the picture on StandBy.

**Music.** Tab bar: Library (songs on the card), Radio (stations). A mini player sits above the tab bar; tapping it raises Now Playing: title, artist, scrubber, previous/play/next, volume.

**Home (indoor climate).** Current temperature and humidity with a comfort note, then day/week charts with min and max.

**Calculator.** No navigation bar. The number in `numeral48` (`numeral34` when that does not fit), right-aligned 8 above the keypad; five columns by four rows of circular keys: digits, point and backspace on the left three columns, the four operators and `=` in ink in the fourth, C/AC, ± and % in the fifth. The pending operator turns from ink to a heavy outline.

**Store.** Large title, a search field and, when the catalog sorts its apps into categories, a segmented control of All and the categories it uses (Tools, Work, Games, Life, in that order); then a grouped list of the catalog's apps, then the installed apps no longer in the store. The field raises the text entry; its text keeps the apps whose Chinese or English name holds it, in either case, within the segment shown (the apps no longer in the store are under All alone), and a row says when none is found. Return with the field emptied shows every app again. Each is an app row: its icon (outlined until it has been fetched; an app no longer in the store shows its package's), its name, and under it the subtitle the catalog gives (else the version and size; the installed version for an app no longer in the store, or that it needs a newer system), with a capsule: outlined Get or Update installs it there and then, filled Open opens it once the app table has it. While it downloads the capsule is a ring that fills round a stop square, and a tap on it cancels; a spinner while it installs or is removed. Get and Update are drawn dotted while another operation runs. Check Again at the bottom, and the reason under it when the last try failed. While it checks, a spinner and Cancel take Check Again's place; until a check has worked since boot, the list holds only Try Again and the installed apps. The rest of a row opens the app's page, laid out as the App Store's: no bar title; the icon, the name, the subtitle and the main action (filled Get, Update or Open, the ring or the spinner, as the row's capsule); under the action the reason an install or a removal of this app failed, or that it needs a newer system; a strip of version, size and developer (the first part of the id); What's New with the version beside it, and the Description, both loaded as the page opens ("Loading…" until then, a line saying so when they cannot be); Preview when the app has screenshots, which shows them full screen and a page each, as Photos shows a picture: no bars until a tap brings the status and navigation bars (with Back) over the top on a paper band, and another takes them away; the page dots on a paper capsule at the bottom when there are two or more; a spinner until a screenshot comes, a line saying so when it cannot; then the installed version when it is not the catalog's, and Remove App at the bottom, which asks first.

**Settings.** Large title, grouped list: Wi-Fi, Sounds, Focus (Do Not Disturb with schedule), Display (appearance, StandBy, auto-lock), Assistant, Weather, Battery, General (About with Licences, Software Update, Date & Time, Language & Region, Storage, Reset). A language change takes effect at once: the app on screen is rebuilt in the new language where the user was (Settings stays on Language & Region, tabbed apps on their tab).

**Control Center.** A dimmed overlay with tiles: Wi-Fi, Do Not Disturb, Dark, Low Power as round toggles; a tall volume slider; now playing with transport; timer and alarm shortcuts.

**Assistant.** A plate rises from the bottom with a live waveform and the transcript; the screen behind stays visible. It dismisses itself when the conversation ends.

**Games (installed apps, level 3).** The game has the whole screen, without a status bar or navigation bar; the home indicator stays at the bottom, and the edge gestures go home and back as in any app. A game may guard its exit: then the first pull up from the bottom, or in from the left where there is a screen to go back to, only shows "再滑一次退出 / Swipe Again to Exit" (from the left "再滑一次返回 / Swipe Again to Go Back") above the home indicator for 2 s, and a second pull from the same edge while it shows goes through. Leaving the game, or covering it with another screen, stops its frames; the status bar comes back on the next screen. Without a touch it locks after the auto-lock time, as any app does.

**Setup.** First boot: "你好 / Hello", language, Wi-Fi, done.
