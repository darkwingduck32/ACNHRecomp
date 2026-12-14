# Native dialogue panel

Add `--dialogue` when building the live resident catalog with `python -m tools.native_scene.player_capture.live_assets`. The external presentation profile reads plain `MsgWin` text, the speaker name and the advance state from the current evaluated layout. The typed stream carries screen sprites for the panel and its glyphs. The standalone viewer draws those sprites through its existing HUD pass.

The panel follows the game's visible text prefix and inherited opacity. It clears during page changes and when the window closes. The current atlas covers common Latin characters. Other writing systems and animated text effects need separate support.

The same dialogue catalog displays evaluated `MsgWinSelWin` choices. The native viewer draws the labels in the game's vertical order and highlights the selected row. In the copied-save session, press Backspace to start the save interaction, Space to open the choices, W or S to move focus, and Space to confirm.

The viewer recognizes the US English save-completion message during the gap in world frames and presents a native Continue card. The desktop test chose Keep Playing, reopened the panel, chose Save and End, and continued from that card to the live title. It observed the game commit the copied save, then reopened the copy with the updated files. The original save stayed byte-identical. All 110 timed choice frames reached the viewer at the 30 fps cap. The p99 frame interval was 33.48 ms and the p01 deadline slack was 4.25 ms. [Save and End desktop proof](/H:/ACNH/ACNHRecomp/private/native-room-route/proof/native-save-menu/desktop-save-menu.json)

﻿# Outdoor clock source observation

The layout is the unique `L_Clock_00` instance of `LClock` in `Layout/MainScreen.Nin_NX_NVN.zs` → `MainScreen.arc` → `blyt/MainScreen.bflyt`. Its child layout is `Layout/LClock.Nin_NX_NVN.zs` → `LClock.arc` → `blyt/LClock.bflyt`. The asset footprint includes `LClock_In`, `LClock_Out`, and `LClock_RegionLanguageType` animations, bfcpx font bindings, and a combined BNTX texture. The authored design is 1920 × 1080. The time and date groups have local Y +52 and −36 under the main capture group at (−910, −416). Root composition, region animation, and text sizing determine the final rendered placements.

MainScreen resolves `/L_Clock_00` at guest `2e03718`. After construction the exact typed clock, with vtable `49fda90`, occupies MainScreen +0x238. The clock updater at `2fc94c8` loads the calendar from the game-owned manager pointer at main +0x4ab32e8 and calendar offset +0x4060. The first eight bytes contain year (u16), then month, day, hour, minute, second, and a trailing byte. It computes game weekday and writes localized layout text before storing the submitted date/time tuple at clock +0x218…0x21f. The formatter obtains authored US English month and weekday names from `String_USen.sarc.zs`, and the AM/PM marker and colon from `LayoutMsg_USen.sarc.zs` / `MainScreen.msbt`.

MainScreen's decision checks `MainUiClockEnable` at `2e0d468` and additional scene/controller state, then converges after writing the requested-show byte at clock +0x2750. The clock update and transition handlers also consult the layout/controller state. Requested-show records the transition request. Rendered animation alpha requires a separate observation. A hidden or inactive clock can skip text publication, so the probe emits separate visibility and date observations and exposes time only after the formatter publishes it. Animating, fully visible and fully hidden render boundaries still need live proof.

| Kind | Fields | Payload |
| --- | --- | --- |
| 100 | Clock, layout binding, zero, cache store site, lifecycle word, animation-state word | Calendar bytes +0x218 through +0x21f, then requested-show word |
| 101 | Clock, layout binding, MainScreen owner, decision join site, lifecycle word, animation-state word | Cached calendar bytes and requested-show word |
| 102 | Clock, layout binding, owner and site | Per-frame row limit exceeded |

The probe bounds each row family to 16 records per sampled frame and qualifies the clock by concrete vtable and current layout binding. The decoder joins family 100 to the same owner-bound clock of family 101. The archived screenshot independently shows “10:00 AM” and “November 22 Sun.” The authored labels and a synthetic typed observation reproduced these literals in CPU tests; the existing screenshot archive has no HUD rows.

## Authored US English clock

`animation.read_clock_animations()` reads the local FLAN records. The eight-frame In animation reaches X +20 on the main and shadow composites and alpha 255 and 150 respectively. The six-frame Out animation reaches X −5 and alpha 0 on both composites. US English uses RegionLanguageType sample 1, selected by guest code at `37ceb30` and passed into the animation scheduler at `3a1ad04`. That sample selects the trailing AM/PM and weekday panes. Two width tracks have duplicate keys at this sample. The parser preserves both authored values pending a solved pane measurement.

`text.read_clock_text()` reads each text pane's font binding, local scale, spacing, anchor, and color. Hour and minute use SystemL at 0.75 scale, the trailing AM/PM uses SystemB at 0.85, month and day use SystemB at 0.8, and weekday at 0.75. The matching authored SystemL and SystemB FCPX design sizes are 96 and 48. The ASCII glyphs shown in the fixture resolve to `nintendoP_Seurat-B.bfttf` from `Font/ScalableFont.sarc.zs`. The two colon marks use authored picture panes. The stock layout also performs dynamic center alignment, text-sized margins and backgrounds, localized width adjustment, and capture-texture composition.

## Solved pane observation

The optional `--solved-panes` adds a read after successful native Pane Calculate at guest `27d6e8`. The `prt1` factories at `3a19b38` and `3b9d318` produce Parts types `4a75fc8`, `4a88bd8`, and `4a8f128`. The observer follows at most 16 parent links and requires one of these types and the inline `L_Clock_00` name. Kind 103 contains pane, Parts root, draw-info, site, parent and native type, followed by the matrix, size, flags, local alpha, inherited alpha, origin and inline name. Kind 104 means the observer exceeded 96 records in a frame.

The same option records kind 105 before the glyph-placement call at `289788`. It uses the text-specific affine already computed on the native stack and the bounded UTF-16 buffer from the accepted named TextBox. `solved.solved_text()` joins these text records to the same native Parts root. `solved.solved_panes()` rejects ambiguous names and duplicate roots. Its `corners()` method uses the origin convention at guest `27d078` and returns solved Y-up layout coordinates.

The copied-save walking orbit at frames 1379–1381 observed lifecycle 4/state 1, requested hidden, and zero effective alpha on both 600 × 300 capture panes. The same concrete Parts root and four solved pane records were present in all three frames. A viewport transform and the relationship between the native Parts pointer and the high-level Clock layout binding require separate proof.

The stationary orbit at the same frames observed lifecycle 4/state 3 and a 10:00 AM, November 22 calendar. All three frames contain 19 stable pane solves and six text solves. The main and shadow alpha are 255 and 150. Their 600 × 300 quads are centered at (−676, −430) in the authored 1920 × 1080 HUD design. The separate weekday capture scales by 0.9 around (147, −38) in the main capture. Add that composite placement first for the weekday, then the main composite center for the screen placement. Centered 1920 × 1080 mapping predicts the screen divider span within three pixels of the 1067 × 600 stock reference, with its longest bright runs on the predicted rows. This check covers the fixture's standard viewport.

The solved weekday spacer width is 24 in the observed US English build. The recovered text anchors in main capture coordinates are hour (−109, 52), minute (15, 52), trailing AM/PM (119, 38), month (−102, −36), and day (41, −36). The weekday glyph anchor is (0, 3) in its own capture. The two colon panes center on (−47, 60) and (−47, 36). The clock owner decision and all observed solves occur before the terrain pass in the stationary fixture.

The weekday material on `P_WeekEnd_00` uses local `bgsh/Clock.glsl`. It takes the constant RGB (250, 255, 230) and uses the blue channel of the intermediate capture as output alpha. The white weekday window and black weekday text create the knockout in that channel. At the selected text size and overlap the resulting coverage is window mask × (1 − text coverage). The stationary screenshot independently shows the internal cutout and stock pale plate.

The optional `glyph_probe` module can compose with a solved pane overlay. It observes the TextBox glyph records at `28984c`, after the record builder at `25022c` and before conversion to GPU glyph data. Each kind 106 row records up to six ordered local glyph quads as (width, height, x, y) and the font size and spacing. Kind 107 signals a frame-budget overflow. `glyph_boxes.glyph_boxes()` joins records to the same typed textbox identity already observed by kind 105.

The stationary glyph witness captured all 20 glyph boxes in each of frames 1379–1381. Runtime sizes are 72 × 93 for hour and minute, 40.8 × 52.7 for AM/PM, 38.4 × 49.6 for month/day, and 36 × 46.5 for weekday. These quads include transparent atlas padding. A stock minute zero occupies a solved 42 × 81.75 quad and leaves roughly the upper 12 image pixels clear at 1067 × 600. Repeated minute zero origins are 47.5 units apart, including one authored spacing unit. The repeated day digit origins are 24.8 units apart. A tight outline atlas needs matching padding or separate contour bounds when using these solved quads.

Install on a new or existing private reference capture mapping. The live observation uses the ordinary capture window and writer.

```powershell
py -m tools.native_scene.hud_capture.overlay --exefs-main private/game/exefs/main --analysis-main private/game/analysis/main.bin --generated-main private/handoff-camera/gen/main --terrain-overlay private/<reference-overlay> --solved-panes
```

# Island Designer picker

Add `--road-picker` to the resident catalog build to include the native panel for the construction picker. The scene overlay observes the evaluated Road layout before drawing. The path pane scale and permit pane alpha identify focus, and the local availability panes supply the enabled and locked states. The parent pane controls the panel opacity. The publisher emits the panel through the native sprite stream for the current scene frame.

Start the viewer with `--input` and set `NX_NATIVE_SCENE_INPUT=1` on the source. Enter opens the picker after construction mode starts. Arrow keys move focus, Space confirms, and Shift closes the picker. The game receives these keys through the existing controller bindings.
