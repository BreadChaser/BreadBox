#pragma once
#include "ui_font.h"
// Single UI style data source. Theme roles provide colors; no component owns a palette.
// Canonical PSX3D v0.5.2 library metrics, shared by BreadBox list surfaces.
#define UI_TOP_SCREEN_WIDTH 400
#define UI_GAME_NOTICE_WIDTH 320
#define UI_GAME_NOTICE_LEFT ((UI_TOP_SCREEN_WIDTH - UI_GAME_NOTICE_WIDTH) / 2)
#define UI_LIST_GLOW_Z .55f
#define UI_LIST_FOCUS_Z .56f
#define UI_LIST_EDGE_Z .57f
#define UI_LIST_TOP 4
#define UI_LIST_ROW 24
#define UI_LIST_ROWS 8               // 8 x 24 from y 4, above the 40 px bar (no context line)
#define UI_LIST_TEXT UI_TEXT_FLOOR    // list rows, values and section heads
#define UI_LIST_CONTEXT_Y 176
#define UI_DIALOG_TEXT UI_TEXT_FLOOR  // dialog and help text, the progress message
#define UI_DIALOG_TEXT_X 16
#define UI_DIALOG_TEXT_Y 38           // under the header's rule (y 26)
#define UI_DIALOG_TEXT_W 288
#define UI_DIALOG_LINE 22             // a line at the floor
#define UI_DIALOG_LINES 7             // 7 x 22 from y 38: the page ends above the 40 px bar
#define UI_LIST_WIDTH 314
#define UI_3D_BADGE_Y_OFFSET 7
#define UI_3D_BADGE_W 30
#define UI_3D_BADGE_EYE_W 5
#define UI_3D_BADGE_EYE_H 4
#define UI_3D_BADGE_GAP 2
#define UI_3D_BADGE_ALPHA 220
#define UI_3D_BADGE_LINE 1
#define UI_FONT_BODY .5f
#define UI_FONT_VALUE .45f
#define UI_FONT_META .42f
#define UI_FONT_SMALL .4f
// Bottom-screen readability floor: no text on the bottom screen is
// drawn smaller than UI_TEXT_FLOOR. Measured in native screenshots: capitals and ascenders 10 px, a line with
// descenders 13-14 px (the system font at .5 was 7 px). Long text is fitted by ui_fit.h: down to the floor,
// then cut with "..." (the full text shows where the item is focused).
#define UI_TEXT_FLOOR .70f
#define UI_TEXT_FLOOR_PX 21.0f        // the same floor for the room's pixel-sized text (font scale = px / 30)
#define UI_FONT_SECTION .40f
#define UI_FONT_CONTEXT .36f
#define UI_FONT_TITLE .9f
#define UI_FONT_SUBTITLE .55f
#define UI_FONT_PAUSED 1.1f
#define UI_ANIMATION_FPS 60.0f
// Calm room motion: one easing curve and shared durations, in seconds.
#define UI_MOTION_CAMERA_S .65f
#define UI_MOTION_UI_S .24f
#define UI_MOTION_DIM_S .15f
#define UI_MOTION_DIM_ALPHA .94f
#define UI_MOTION_FULL_ALPHA 1.0f
// A destructive dialog answers only a press made after it has been up this long: the second tap of a double
// tap that opened it never confirms it (the same span the old OUT + IN dim gave).
#define UI_MOTION_CONFIRM_S .3f
#define UI_MOTION_CONFIRM_MS ((unsigned)(UI_MOTION_CONFIRM_S * UI_MOTION_CLOCK_HZ))
#define UI_MOTION_PHASE_OUT 1u
#define UI_MOTION_PHASE_SHIFT 24     // ui_resume_pending: the phase above, the clock below
#define UI_MOTION_PHASE_WAIT 2u
#define UI_MOTION_PHASE_IN 3u
#define UI_MOTION_PHASE_HOLD 4u
#define UI_MOTION_BUFFER_MS ((unsigned)(UI_MOTION_DIM_S * UI_MOTION_CLOCK_HZ))
#define UI_MOTION_TURN_S .35f
#define UI_MOTION_CASE_S .65f
#define UI_MOTION_LAUNCH_S .4f
#define UI_MOTION_INTRO_S .4f
#define UI_MOTION_SETTLE_RATE 18.0f
#define UI_MOTION_CARD_TRAVEL 12.0f
#define UI_MOTION_QUIT_RADIANS .28f
#define UI_REPEAT_DELAY 18
#define UI_REPEAT_INTERVAL 4
// Frozen original composition coordinates and vector-asset geometry. These
// are shared compatibility tokens, not per-screen styling overrides.
#define UI_PROGRESS_PERCENT_MAX 100
#define UI_PROGRESS_BAR_Y 125
#define UI_PROGRESS_TEXT_CENTER_X 160
#define UI_PROGRESS_BAR_WIDTH 240
#define UI_SCREEN_HEIGHT 240
#define UI_PROGRESS_BAR_WIDTH_F 240.0f
#define UI_PROGRESS_TEXT_WIDTH 296
#define UI_BOTTOM_SCREEN_WIDTH 320
#define UI_BOTTOM_SCREEN_WIDTH_F 320.0f
#define UI_PROGRESS_BAR_HEIGHT 4
#define UI_PROGRESS_BAR_X 40
#define UI_PROGRESS_TEXT_Y 95

// Original style-7 touch bar metrics.
#define BAR_TOP 200          // 40 px: the icon and a caption at the text floor (was 208, captions .36)
#define BAR_ICON_Y 210.0f    // icon centre
#define BAR_ICON_ALONE_Y 220.0f // icon centre of an icon-only tab (the bar's middle)
#define BAR_ICON_R 10        // icon size (bar_icon's r)
#define BAR_GLYPH_SIZE UI_TEXT_FLOOR   // the button's glyph beside an icon
#define BAR_GLYPH_GAP 4
#define BAR_PILL_PAD 4            // SELECT / START: the pill around the button's name
#define BAR_CAPTION_Y 230.0f // caption centre
#define BAR_CAPTION UI_TEXT_FLOOR    // caption size; at the floor a long word is cut with "..."
#define BAR_CAPTION_MIN UI_TEXT_FLOOR
#define UI_GAME_CLEAR C2D_Color32(0, 0, 0, 255)

// Depth layers (citro2d z; larger is nearer). Text and icons sit at UI_Z_TEXT, panels behind them, fades in front.
#define UI_Z_BACKDROP .1f        // the full-screen fill behind a screen
#define UI_Z_BAND 0.65f          // a banner or the touch bar's face, under the text
#define UI_Z_NOTICE 0.66f        // a notice or help panel, just above the bands and under the text
#define UI_Z_TEXT 0.7f
#define UI_Z_COVER 0.95f         // a fade that is meant to hide what is under it
#define UI_Z_STEP 0.001f         // the smallest layer step: a detail drawn over (or under) its base shape
#define UI_PLAY_Z_ACCENT 0.58f   // the accent edges of the touch buttons
#define UI_ALPHA_OPAQUE 255      // an alpha channel at full strength
#define UI_ALPHA_SHIFT 24        // alpha byte in a packed RGBA color
// Margins of the text pages.
#define UI_WRAP_X 14             // a wrapped paragraph's left edge on the bottom screen
#define UI_WRAP_W 292            // and its width
#define UI_SHARE_LEFT 20         // the Share page's text
#define UI_BROWSER_LEFT 16       // the games-folder page's text
// The room's home tiles on the bottom screen: a hero tile, a middle row and two small tiles.
#define UI_HOME_MARGIN 8         // the outer margin of the tile grid
#define UI_HOME_TILE_W 304       // a full-width tile
#define UI_HOME_HALF_W 149       // half-width tiles, side by side
#define UI_HOME_COL2_X 163       // the second column's left edge
#define UI_HOME_HERO_H 94
#define UI_HOME_MID_Y 108
#define UI_HOME_MID_H 76
#define UI_HOME_SMALL_Y 190
#define UI_HOME_SMALL_H 42

// Header placement shared by app and standalone.
#define UI_HEADER_LEFT 10
#define UI_HEADER_TITLE_Y 4
#define UI_HEADER_TITLE_SIZE .62f    // the title font (wider and lighter than the system font): 10 px capitals
#define UI_HEADER_RIGHT 310
#define UI_HEADER_RIGHT_Y 6
#define UI_HEADER_RULE_Y 26

#define UI_TOUCH_STICK_X UI_PLAY_STICK_CENTER_X
#define UI_TOUCH_STICK_Y UI_PLAY_STICK_CENTER_Y
#define UI_HELP_TOP 150

// Standalone compatibility viewport metrics.
#define UI_BROWSER_LIST_Y 40
#define UI_BROWSER_ROW_H 23
#define UI_BROWSER_ROWS 6
#define UI_LIBUI_ROW_H 24
#define UI_LIBUI_ROWS 8
#define UI_SETTINGS_UI_VISIBLE_ROWS 6

#define UI_ICON_DRAW_SECONDS 0.8f
#define UI_ICON_BREATH_SECONDS 3.6f
#define UI_ICON_GLOW_SCALE 1.625f

// Controller animation/input timings use the same style data.
// Save slot postcards (components/postcards.inc). Bottom: the board on the shared side-bar page, one cork board in the
// Room looks and the same cards flat in the list looks: a strip on top (the frame being saved, the Continue point, or a
// question) over twelve slots in a 4 x 3 grid; top: the chosen card large.
#define UI_PC_SHEET_W 227
#define UI_PC_SHEET_Y 10
#define UI_PC_SHEET_H 220
#define UI_PC_BOARD_INSET 2            // the board's edge from the page's content area
#define UI_PC_BOARD_PAD 6              // the board's edge to its cards (the frame's width inside it)
#define UI_PC_FRAME 3
#define UI_PC_CORK_SHADE 90
#define UI_PC_COLS 4
#define UI_PC_ROWS 3
#define UI_PC_GAP 5                    // between cards, strip and grid
#define UI_PC_STRIP_H 40
#define UI_PC_STRIP_LINE 15            // the pitch of a question on two lines
#define UI_PC_STRIP_PIC_W 44
#define UI_PC_STRIP_TEXT_X 52          // the strip's writing, from its left edge
#define UI_PC_CONT_TILT 0.05f
#define UI_PC_CONT_EDGE 3
#define UI_PC_CONT_STAMP_W 14
#define UI_PC_CONT_STAMP_H 18
#define UI_PC_CONT_STAMP_UP 4
#define UI_PC_NOTE_X 18
#define UI_PC_NOTE_Y 130
#define UI_PC_NOTE_W 84
#define UI_PC_NOTE_H 42
#define UI_PC_NOTE_TILT 0.03f
#define UI_PC_NOTE_RULE 14
#define UI_PC_NOTE_PAD 5
#define UI_PC_NOTE_TITLE_Y 3
#define UI_PC_NOTE_LINE_Y 22
#define UI_PC_TILT_MUL 37
#define UI_PC_TILT_MOD 7
#define UI_PC_TILT_MID 3
#define UI_PC_TILT_STEP 0.018f
#define UI_PC_INSET 2
// A card's caption: its handwriting (at the floor size) stands on a baseline UI_PC_CAPTION_PAD above the card's
// foot, its capitals UI_PC_CAPTION_PAD under the picture. The strip is made from the font's own measures: it was
// 11 px for the .38 hand, and at the floor the baseline fell 3 px below the card.
#define UI_PC_CAPTION_PAD 2
#define UI_PC_CAPTION (UI_PC_CAPTION_PAD * 2 + UI_PC_HAND_TINY * UI_FONT_CAP)   // 14
#define UI_PC_CAPTION_X (UI_PC_CONT_EDGE + UI_PC_CAPTION_PAD)   // the same margin on every card: clear of Continue's edge
#define UI_PC_SLANT_ROOM (UI_PC_HAND_SLANT * UI_PAPER_CAP)    // slanted capitals lean this far right of the baseline
#define UI_PC_PIN_R 2.6f
#define UI_PC_PIN_DOWN 3
#define UI_PC_GLOW 3
#define UI_PC_GLOW_ALPHA 110
#define UI_PC_NAME_CHARS 12            // a card's number written out
#define UI_PC_ASK_CHARS 32             // a line of the strip
#define UI_PC_ASK_LINES 2              // a question wraps onto two lines of the strip
#define UI_PC_PIN_MASK 3               // four pin colours
#define UI_PC_HALF 2.0f                // the middle of a count of lines
#define UI_PC_RGB_MASK 0x00ffffff        // the colour channels of a packed colour
#define UI_PC_RGB_BITS 24
#define UI_PC_CHANNEL_BITS 8
#define UI_PC_CHANNEL_MAX 255
// The side bar on the Room's cork: its buttons stand on paper tags pinned to the board (the postcards' own family). The places, sizes,
// icons, letters and touch areas stay the shared bar's.
#define UI_PC_TAG_HL_PAD 3              // the highlighter on a pressed tag
#define UI_PC_TAG_CUT 7                 // the cut top left corner of a tag, with the pin through it
#define UI_PC_TAG_PIN 5
#define UI_PC_TAG_TILT 0.009f           // at most one degree, to leave cork between tags
#define UI_PC_TAG_MUL 3
#define UI_PC_TAG_MOD 5
#define UI_PC_TAG_MID 2

#define UI_PC_SEL_LINE 2               // the chosen card's bright edge
#define UI_PC_LIFT_SCALE 0.035f
#define UI_PC_LIFT_Y 3
#define UI_PC_CARD_SHADOW_X 2
#define UI_PC_CARD_SHADOW_Y 3
#define UI_PC_SHADOW_X 4
#define UI_PC_SHADOW_Y 5
#define UI_PC_SHADOW_ALPHA 120
#define UI_PC_EMPTY_ALPHA 150
#define UI_PC_RULE_ALPHA 90
#define UI_PC_TOSS_DX 8
#define UI_PC_TOSS_DY 18
#define UI_PC_TOSS_SPIN 0.04f
#define UI_PC_STAMP_SPEED 2.5f
#define UI_PC_STAMP_DROP 0.06f
#define UI_PC_STAMP_TILT 0.08f
#define UI_PC_SAVED_W 34
#define UI_PC_SAVED_H 14
#define UI_PC_SAVED_LINE 1.5f
#define UI_PC_HAND_SLANT 0.22f
#define UI_PC_HAND_BIG 0.62f
#define UI_PC_HAND_SMALL UI_TEXT_FLOOR   // the corkboard's handwriting on the bottom screen: the floor (was .46 / .38)
#define UI_PC_HAND_TINY UI_TEXT_FLOOR
#define UI_PC_TOP_CY 116
#define UI_PC_TOP_NOTICE_Y (UI_PC_TOP_CY + UI_PC_TOP_H / 2 - UI_CARD_ROW)
#define UI_PC_TOP_W 340
#define UI_PC_TOP_H 206
#define UI_PC_TOP_TILT 0.02f
#define UI_PC_TOP_DEPTH 0.6f
#define UI_PC_TOP_BORDER 4
#define UI_PC_TOP_PIC_X 12
#define UI_PC_TOP_PIC_Y 12
#define UI_PC_TOP_PIC_W 228
#define UI_PC_TOP_PIC_H 160
// the printed footer: its capitals centred between the picture's border and the card's foot, the same 12 px in
// from either side as the picture
#define UI_PC_TOP_FOOT_BASE ((UI_PC_TOP_PIC_Y + UI_PC_TOP_PIC_H + UI_PC_TOP_BORDER + UI_PC_TOP_H + UI_FONT_VALUE * UI_FONT_CAP) / 2)
#define UI_PC_TOP_FOOT_W 316
#define UI_PC_TOP_STAMP_X 282
#define UI_PC_TOP_STAMP_Y 10
#define UI_PC_TOP_STAMP_W 46
#define UI_PC_TOP_STAMP_H 46
#define UI_PC_STAMP_INSET 3
#define UI_PC_STAMP_PAD 2              // the label's baseline and sides, inside the stamp's field
#define UI_PC_STAMP_LABEL_MIN .24f     // a long label ("CONTINUE") shrinks to fit, never cut
#define UI_PC_PERF_STEP 4
#define UI_PC_PERF_R 1.2f
#define UI_PC_TOP_MARK_X 271            // clear of the picture's border; the waves end inside the card
#define UI_PC_TOP_MARK_Y 40
#define UI_PC_TOP_MARK_R 25             // the widest date ("MAY 30") and the time fit the inner ring at UI_PC_MARK_TEXT
#define UI_PC_MARK_GAP 3
#define UI_PC_MARK_SEGS 24
#define UI_PC_MARK_LINE 1.2f
#define UI_PC_MARK_TEXT UI_FONT_CONTEXT
#define UI_PC_MARK_TEXT_GAP 3           // the date's baseline to the time's capitals; the pair centred in the ring
#define UI_PC_WAVES 4
#define UI_PC_WAVE_SEGS 9
#define UI_PC_WAVE_GAP 2
#define UI_PC_WAVE_DX 4
#define UI_PC_WAVE_DY 5
#define UI_PC_WAVE_SPAN 8
#define UI_PC_WAVE_FREQ 0.9f
#define UI_PC_WAVE_AMP 1.4f
#define UI_PC_TAU 6.2831853f
#define UI_PC_TOP_TEXT_X 252
#define UI_PC_TOP_TEXT_W 76
#define UI_PC_TOP_RULE_Y 92
#define UI_PC_TOP_RULE_DY UI_PAPER_LINE   // the address lines on the back: the paper pitch; the writing sits on the first
#define UI_PC_TOP_RULES 4
#define UI_PC_HOUR 3600
#define UI_PC_MINUTE 60
#define UI_PC_Z_BACK 0.10f
#define UI_PC_Z_BACKDROP 0.27f   // above the side-bar page (r15 paper .14, rules .16, frame .20, rail .24, divider .26), under its buttons (.32 and up)
#define UI_PC_Z_FRAME 0.275f
#define UI_PC_Z_CORK 0.278f
#define UI_PC_Z_SHADOW 0.281f
#define UI_PC_Z_GLOW 0.284f
#define UI_PC_Z_SIDE 0.289f
#define UI_PC_Z_TAG 0.345f   // paper under the rail ink
#define UI_PC_Z_TAG_HL 0.35f
#define UI_PC_Z_PAPER 0.3f
#define UI_PC_Z_BORDER 0.31f
#define UI_PC_Z_INK 0.32f
#define UI_PC_Z_PIC 0.34f
#define UI_PC_Z_STAMP 0.36f
#define UI_PC_Z_PERF 0.37f
#define UI_PC_Z_FIELD 0.38f
#define UI_PC_Z_MARK 0.40f
#define UI_PC_Z_SAVED 0.42f
#define UI_PC_Z_PIN 0.45f
// The Continue postcard (postcards.inc pc_continue_card): the room's Continue place and the Continue? question on
// the bottom screen, flat on the desk.
// Laid out bottom-up: the printed foot line, the name on 1-3 ruled lines, the picture in the space left; the
// system's stamp top right with the postmark over it, "Continue" handwritten in red under the stamp.
#define UI_PC_CC_X 8
#define UI_PC_CC_Y 6
#define UI_PC_CC_W 304
#define UI_PC_CC_H 190                // to 196: the 40 px bar below
#define UI_PC_CC_PAD 12               // the paper's margin: picture, ruled lines, stamp
#define UI_PC_CC_TEXT_X 14            // the printed lines
#define UI_PC_CC_NAME_W 284           // the ruled lines from the pad to 8 px short of the edge, and the name on them
#define UI_PC_CC_FOOT (UI_PC_CC_H - UI_PC_CC_PAD)    // the foot line's baseline ("Left off ...")
#define UI_PC_CC_NAME_LINES 3
#define UI_PC_CC_ALERT_LINES 2        // a red foot (Start over failed) may take two lines
#define UI_PC_CC_COL_W 100            // the right column the picture leaves free (stamp, "Continue")
#define UI_PC_CC_COL_GAP 8
#define UI_PC_CC_FRAME 4              // the picture's wax frame
#define UI_PC_CC_ASPECT (4.0f / 3.0f)   // the frame without a picture
#define UI_PC_CC_STAMP_W 48
#define UI_PC_CC_STAMP_H 54
#define UI_PC_CC_STAMP_Y 10
#define UI_PC_CC_STAMP_SIDE 0         // the label at the floor takes the field's whole width (three capitals)
#define UI_PC_CC_MARK_DX 4            // the postmark's centre: left of the stamp's edge, over it
#define UI_PC_CC_MARK_Y 30
#define UI_PC_CC_MARK_R 17
#define UI_PC_CC_TITLE_SIZE UI_CARD_TITLE_SIZE       // "Continue" / "Continue?": the card title's size, down to the floor
#define UI_PC_CC_TITLE_Y (UI_PC_CC_STAMP_Y + UI_PC_CC_STAMP_H + 30)   // its baseline, under the stamp
#define UI_PC_CC_TITLE_R 14           // its right end, in from the card's edge
#define UI_PC_CC_TITLE_GAP 12         // its room starts this far right of the picture's frame
#define UI_PC_CC_EMPTY_LINE 122       // the blank card: "Nothing to continue" on this ruled line, one above and below
#define UI_PC_CC_EMPTY_ALPHA 153      // the blank stamp's outline (.6)
#define UI_PC_CC_PAPER_MID 115        // the paper's two other corners: paper .55, edge .45
// The room's paper cards on the bottom screen (shelf_scene_draw.c): text sizes in pixels (font scale = px / 30)
// and the step between their lines. Readable on a real Old 3DS.
#define UI_ROOM_ROW_PX UI_TEXT_FLOOR_PX      // the Collection card's rows
#define UI_ROOM_VALUE_PX UI_TEXT_FLOOR_PX    // their counts
#define UI_ROOM_LINE_PX UI_TEXT_FLOOR_PX     // "Last played", "Play time", a place's rows
#define UI_ROOM_HINT_PX UI_TEXT_FLOOR_PX     // the line along the card's foot
#define UI_ROOM_MIN_PX UI_TEXT_FLOOR_PX      // every line shrinks only to this, then is cut with "..."
#define UI_ROOM_TINY_PX UI_TEXT_FLOOR_PX     // the picture's label
// The paper cards' geometry (card-local coordinates; shelf_scene_text_at's y is the baseline region, see shelf_scene_draw.c).
#define UI_ROOM_CARD_X 26             // the place / catalog card
#define UI_ROOM_CARD_Y 22
#define UI_ROOM_CARD_W 268
#define UI_ROOM_CARD_H 170            // to 192: the bar starts at 200
#define UI_ROOM_MARGIN_X 42           // the red margin line (card coordinates)
#define UI_ROOM_TEXT_X (UI_ROOM_MARGIN_X + UI_PAPER_MARGIN_GAP)   // text starts right of the red margin
#define UI_ROOM_TEXT_R 260            // and ends here (right-aligned values, the corner)
#define UI_ROOM_VALUE_X 150           // the value column of a card's info rows
#define UI_ROOM_RULE_Y 24             // the red rule: the header row's title stands on it (ui_card_header, as the pause card)
#define UI_ROOM_ROWS_Y (UI_ROOM_RULE_Y + UI_PAPER_LINE)   // the body starts on the first ruled line under the rule
#define UI_ROOM_LINE_STEP UI_PAPER_LINE
#define UI_ROOM_LIST_STEP UI_PAPER_LINE   // the Collection card's list rows
#define UI_ROOM_HINT_Y (UI_ROOM_RULE_Y + 6 * UI_PAPER_LINE)        // the foot line of the place card (its last ruled line)
#define UI_ROOM_RULE_FOOT 6           // ruled lines stop this far above the card's bottom edge
#define UI_ROOM_GAP 10                // between a label and its value
#define UI_ROOM_LABEL_MAX .55f        // an info row's label takes at most this share of the line
#define UI_ROOM_STAR_UP (UI_PAPER_CAP / 2)   // the Favorites star beside its row: centred on the capitals
#define UI_ROOM_STAR_R 6
#define UI_ROOM_STAR_W 16
#define UI_ROOM_DOT_R 4               // a card's page dots (the welcome), bottom right on the foot line
#define UI_ROOM_DOT_STEP 12
#define UI_ROOM_DOT_Y (UI_ROOM_HINT_Y - UI_PAPER_CAP / 2)
#define UI_ROOM_ICON_PX 14            // a row's icon in the card's margin
#define UI_ROOM_STAMP_Y 98            // in the empty ruled lines between the title and the foot line (never over text)
// the bookshelf close-up: the selected box tips out this far (mm) as the camera reaches it;
// after this many seconds still it would come out by itself (0: never, A takes it out)
#define UI_SHELF_TIP_MM 18.0f
#define UI_SHELF_SPINE_Z_MM 40.0f   // the spines stand this far behind the shelf's front edge, 35 mm deeper than in 0.9.5
#define UI_SHELF_AUTO_TAKEOUT_S 0.0f
#define UI_SHELF_COVER_WAIT_S 0.6f   // A waits at most this long for the cover, back and case texture before the take-out (the case moves out in 0.65 s)
#define UI_SHELF_HANDS_WAIT_S 0.6f   // ... and for the hands' file (read by the later thread after a game's saves, ahead of its bookkeeping): no longer than the cover wait, then the take-out starts without them
// Pause card (ui_pause_scene, ui_tag, ui_card_*): the paused game in a wooden CRT on the wall, its title
// on a hang tag, and the menu on a ruled notebook card. Every number the three components draw.
#define UI_CRT_CX 156                 // the CRT's centre on the top screen
#define UI_CRT_CY 114
#define UI_CRT_GLASS_W 262            // the largest glass: the game's box is fitted inside
#define UI_CRT_GLASS_H 196
#define UI_CRT_PAD 13                 // bezel width around the glass
#define UI_CRT_RADIUS 17
#define UI_CRT_LIP 3                  // inner lip around the glass
#define UI_CRT_SHADOW_X 2
#define UI_CRT_SHADOW_Y 4
#define UI_CRT_SHADOW_ALPHA 110
#define UI_CRT_PLANK 24               // wall boards
#define UI_CRT_PLANK_ALPHA 70
#define UI_CRT_GLOW_ALPHA 90          // light along the bezel's top edge
#define UI_CRT_PAUSE_X 9              // the pause mark in the glass corner, from the glass's bottom left
#define UI_CRT_PAUSE_Y 20
#define UI_CRT_PAUSE_W 3
#define UI_CRT_PAUSE_H 11
#define UI_CRT_PAUSE_GAP 6
#define UI_CRT_Z_WALL 0.1f
#define UI_CRT_Z_BEZEL 0.3f
#define UI_CRT_Z_GLASS 0.4f
#define UI_CRT_Z_MARK 0.6f
#define UI_TAG_X 297                  // left edge of the hang tag on the top screen
#define UI_TAG_Y 16
#define UI_TAG_W 100
#define UI_TAG_PAD 7
#define UI_TAG_TOP 21                 // paper above the first line (the string hole sits in it)
#define UI_TAG_CUT 11                 // clipped upper corners
#define UI_TAG_HOLE_Y 9
#define UI_TAG_HOLE_R 3.2f
#define UI_TAG_STRING_DX 26
#define UI_TAG_STRING_W 1.4f
#define UI_TAG_TILT 0.055f            // radians, clockwise
#define UI_TAG_TITLE_SIZE 0.5f
#define UI_TAG_TITLE_LINE 15
#define UI_TAG_TITLE_LINES 3
#define UI_TAG_LINE_SIZE 0.40f        // a line too wide shrinks to UI_FONT_CONTEXT before it is cut (was .36, cut)
#define UI_TAG_LINE 13
#define UI_TAG_LINES 3
#define UI_SETTINGS_DESC_CAP 256      // room for one description while the box draws it
#define UI_SETTINGS_DESC_MAX 150      // characters of a row's top-screen description that surely fit its box
#define UI_TAG_BODY_LINES 4           // a sentence wrapped by width under the lines (the settings help)
#define UI_TAG_GAP 6                  // above and below the rule
#define UI_TAG_DEPTH -1.2f            // pops out of the screen (negative: toward the viewer)
#define UI_TAG_SHADOW 2
#define UI_TAG_SHADOW_ALPHA 90
#define UI_TAG_Z 0.62f
// Ruled paper. Every ruled card (the Settings /
// pause card, the room and game cards, the postcard's back) uses one pitch for its ruled lines and its lines of
// text, and each text's baseline sits on a ruled line like handwriting (descenders cross it). Headers sit on the
// red rule; tabs stay in the unruled top margin. tests/ui_paper checks it from these tokens.
#define UI_PAPER_LINE 22              // the pitch: one line of text at the floor per ruled line
// Where the letters stand in the font's 30 px cell is the loaded font's own (ui_font.h): Nintendo's system font
// stands lower in its cell than Azahar's replacement (about 3 px on hardware).
#define UI_FONT_BASELINE ui_face_baseline(UI_FACE_SYSTEM)
#define UI_TITLE_FONT_BASELINE ui_face_baseline(UI_FACE_TITLE)
#define UI_PAPER_CAP 10               // capitals at the floor stand this tall on their line
#define UI_FONT_CAP (UI_PAPER_CAP / UI_TEXT_FLOOR)   // system font: capitals per unit of text size (14.3 px at 1.0)
#define UI_TEXT_CENTRED_TOP(cy, size) ((cy) + (size) * (UI_FONT_CAP / 2 - UI_FONT_BASELINE))   // the cell top that centres capitals on cy
#define UI_PAPER_MARGIN_GAP 6         // text starts this far right of the red margin line
#define UI_PAPER_TOP(line, size) ((line) - (size) * UI_FONT_BASELINE)          // the cell top that puts a baseline on a line
#define UI_PAPER_TITLE_TOP(line, size) ((line) - (size) * UI_TITLE_FONT_BASELINE)
#define UI_PAPER_MARK_Y(line) ((line) - UI_PAPER_CAP / 2.0f)                     // icons and arrows: centred on the capitals
#define UI_CARD_X 9                   // the notebook card on the bottom screen
#define UI_CARD_Y 7
#define UI_CARD_W 302
#define UI_CARD_H 191                 // to 198: the bar starts at 200
#define UI_CARD_HALF_W (UI_CARD_W / 2.0f)
#define UI_CARD_HALF_H (UI_CARD_H / 2.0f)
#define UI_PAPER_RULE_PX 1
#define UI_CARD_SHADOW 3
#define UI_CARD_MARGIN_X 48           // red margin line
#define UI_CARD_ICON_X 30             // centre of the row icons
#define UI_CARD_TEXT_X (UI_CARD_MARGIN_X + UI_PAPER_MARGIN_GAP)
#define UI_CARD_RIGHT 12              // gap between values and the card's right edge
#define UI_VALUE_CARD_X 12            // top screen: the slip with a cut row's whole text (ui_value_card)
#define UI_VALUE_CARD_W 376
#define UI_VALUE_CARD_BOTTOM 234
#define UI_VALUE_CARD_PAD 6
#define UI_VALUE_CARD_LINES 9         // includes one continuation line for a paged value
#define UI_VALUE_CARD_CUE_LINES 1
#define UI_COST_MAJOR_R 235           // the cost note's marker: red for a major cost ...
#define UI_COST_MAJOR_G 56
#define UI_COST_MAJOR_B 44
#ifndef UI_COST_MINOR_R
#define UI_COST_MINOR_R 255           // ... and yellow for a minor one (the selection's yellow, UI_MARK_YELLOW)
#define UI_COST_MINOR_G 214
#define UI_COST_MINOR_B 30
#endif
#define UI_COST_INK(c) ((255.0f - (c)) / 255.0f * UI_MARK_STRENGTH)   // how much the stroke darkens a channel (ui_mark.h)
#define UI_COST_INK_MAJOR_R UI_COST_INK(UI_COST_MAJOR_R)
#define UI_COST_INK_MAJOR_G UI_COST_INK(UI_COST_MAJOR_G)
#define UI_COST_INK_MAJOR_B UI_COST_INK(UI_COST_MAJOR_B)
#define UI_COST_INK_MINOR_R UI_COST_INK(UI_COST_MINOR_R)
#define UI_COST_INK_MINOR_G UI_COST_INK(UI_COST_MINOR_G)
#define UI_COST_INK_MINOR_B UI_COST_INK(UI_COST_MINOR_B)
#define UI_COST_BAR_MAJOR C2D_Color32(200, 48, 48, 255)   // the list looks' flat bar, same two colours
#define UI_COST_BAR_MINOR C2D_Color32(226, 170, 30, 255)
#define UI_COST_BAR_INK_MAJOR C2D_Color32(255, 255, 255, 255)
#define UI_COST_BAR_INK_MINOR C2D_Color32(24, 18, 8, 255)
#define UI_DESC_NOTE_BASE 14          // the cost note: its text line top to the stroke's baseline
#define UI_DESC_NOTE_PAD 1            // and the flat bar's margin above the line
#define UI_DESC_LINES 3               // the description box (ui_desc_box) takes the value card's geometry: at most three lines
#define UI_DESC_PAGE_LINES 6          // a page's own long text (the Button mappings explanation) may take this many
#define UI_DESC_TYPE_BYTES 96         // the kind line (with its page cue) of a cheat
#define UI_DESC_PAGE_S 3              // seconds a page of a long description stays before the next
#define UI_DESC_TYPE_LINE 14          // its optional small line above them
#define UI_VALUE_CARD_PAGE_MARK_W 60  // SELECT cue and next-page arrow
#define UI_CARD_RULE_Y 43             // the red rule under the header: the title and the right-hand eyebrow sit on it
#define UI_CARD_TITLE_SIZE 0.8f
#define UI_CARD_TITLE_MIN UI_TEXT_FLOOR
#define UI_CARD_ROWS_Y (UI_CARD_RULE_Y + 1)   // row k's band runs from line k to line k+1; its text sits on line k+1
#define UI_CARD_ROW UI_PAPER_LINE     // one row per ruled line
#define UI_CARD_ROWS 6
#define UI_CARD_ROW_NAME_BYTES 255    // the longest row name drawn (bytes)
#define UI_ROW_HASH_SEED 2166136261u   // FNV-1a: tells two rows that start alike apart
#define UI_ROW_HASH_PRIME 16777619u
#define UI_SETUP_COVER_PAD 8
#define UI_SETUP_COVER_INSET (2*UI_SETUP_COVER_PAD)
#define UI_SETUP_COVER_TOP 8
#define UI_SETUP_COVER_HEIGHT 21
#define UI_SETUP_COVER_BASELINE 4
#define UI_SETUP_TRANSFER_ROW 5
#define UI_SETUP_TITLE_ROW 6
#define UI_SETUP_DETAIL_ROW 7
#define UI_SETUP_LINE 16              // ruled Setup notebook rows
#define UI_CARD_VALUE_GAP 8           // between a row's name and its value
#define UI_CARD_ROW_SIZE UI_TEXT_FLOOR
#define UI_CARD_VALUE_SIZE UI_TEXT_FLOOR
#define UI_CARD_VALUE_MAX .5f         // a value takes at most this share of the row; the label gets the rest
#define UI_CARD_ICON_SIZE 11
#define UI_CARD_DIM_ALPHA 110
#define UI_PAUSE_STAMP_PAPER 150      // the SAVED postmark (on the paused picture's corner): its paper disc's alpha
#define UI_CARD_STAMP_R 21
#define UI_CARD_STAMP_TILT -0.2f
#define UI_CARD_STAMP_SEGS 28
#define UI_CARD_ARROW 3.5f            // arrows around a value that left / right change
#define UI_CARD_Z_SHADOW 0.2f
#define UI_CARD_Z_PAPER 0.3f
#define UI_CARD_Z_RULE 0.32f
#define UI_CARD_Z_SELECT 0.34f
#define UI_CARD_Z_NOTICE_LINE 0.37f   // the notice's own ruled line, over its strip (UI_CARD_Z_SELECT + .02)
#define UI_CARD_SUN_STEP 0.7853982f
#define UI_CARD_NUDGE 2               // the selected row's text drifts right
#define UI_CARD_NOTICE_H UI_PAPER_LINE   // the notice strip along the foot (it covers the last ruled line; the text stands on UI_CARD_NOTICE_LINE)
#define UI_CARD_NOTICE_LINES 3
#define UI_CARD_NOTICE_SIZE UI_TEXT_FLOOR
#define UI_CARD_FOOT_MARGIN 5         // paper under the notice's baseline: its descenders (3.5 px at the floor) stay on the card
#define UI_ROOM_CARD_ROWS 7
#define UI_ROOM_CARD_PEEK 16          // the next printed row extends behind the action bar
#define UI_ROOM_CARD_ROWS_Y (BAR_TOP - UI_ROOM_CARD_ROWS * UI_CARD_ROW - UI_ROOM_CARD_PEEK)
#define UI_ROOM_CARD_RULE_Y (UI_ROOM_CARD_ROWS_Y - 1)
#define UI_ROOM_CARD_BODY_BOTTOM (BAR_TOP - UI_CARD_FOOT_MARGIN)
#define UI_ROOM_CARD_FOLLOW_START 4   // first row that pulls the sheet up, counting from zero
#define UI_ROOM_EMPTY_TEXT_MAX 640
#define UI_ROOM_PROSE_TEXT 1024             // the Room sheet keeps one wrapped text this long (ui_card.c)
#define UI_ROOM_PROSE_LINES 48
#define UI_ROOM_PROSE_LINE 256
#define UI_MARQUEE_KEY 384                // a scrolling line's identity and text (ui_marquee.h)
#define UI_MARQUEE_HOLD_START 1.5f        // it rests at its start this long,
#define UI_MARQUEE_SPEED 30.0f            // glides at this many pixels a second,
#define UI_MARQUEE_HOLD_END 1.0f          // rests at its end this long, then starts again
#define UI_MOTION_EPSILON .002f           // a slide this close to its end has arrived
// The page curl between a menu and its sub pages (page_turn.h): the touch screen's page peels off from its bottom-right
// corner on the way in and folds back in from it on the way out.
#define UI_PAGE_TURN_S .27f               // forward: the page folds away
#define UI_PAGE_TURN_QUESTION_S .14f      // the sheet clears in time for the full destructive-confirm wait
#define UI_PAGE_TURN_BACK_S .20f          // back: the earlier page folds back in
#define UI_PAGE_CURL_EASE .55f            // quick at the corner, slower while the page lifts, quick off (0: even speed)
#define UI_PAGE_TURN_TOP_FADE_S .12f      // pagetop=fade: the top screen cross-fades to the new page this fast
#define UI_PAGE_TURN_STALL_S .25f         // a frame longer than this (Home, sleep, a dialog): the turn has ended
#define UI_PAGE_TURN_STEP_S (1.0f / 30)   // the most one slow frame advances the turn: no jump after a hitch
#define UI_PAGE_TURN_ARM_S 1.0f           // a page that takes longer than this to show its first frame: no turn
#define UI_PAGE_TURN_LINEAR_KEEP (1536u * 1024)   // no turn when its two pictures would leave less linear memory
#define UI_PAGE_TURN_HEAP_KEEP (1024u * 1024)   // no back art read (file, texture import) with less heap than this free
#define UI_PAGE_BACK_LINEAR (72u * 1024)        // the back art's linear texture (64 KiB) and its rows
#define UI_PAGE_PIC_BYTES (256u * 328u * 4u)     // one picture of the touch screen (256 wide texture, 320 rows and a tile row of margin)
#define UI_PAGE_CURL_LINEAR (2u * UI_PAGE_PIC_BYTES + UI_PAGE_TURN_LINEAR_KEEP)   // linear memory a curl needs free: its two pictures above the keep floor
#define UI_PAGE_BACK_FLOOR (UI_PAGE_BACK_LINEAR + UI_PAGE_CURL_LINEAR)             // back art only when the art and the curl both fit (one floor for both)
#define UI_PAGE_CURL_ANGLE_START 20.0f    // the pull, degrees above straight left, as the corner lifts...
#define UI_PAGE_CURL_ANGLE_END 38.0f      // ...and as the page leaves (the fold turns as it goes)
#define UI_PAGE_CURL_RADIUS 12.0f         // the roll at the fold; pagecurl=flat (0) is the sharp fold
#define UI_PAGE_CURL_ROLL_BANDS 6         // bands across the visible half of the roll (and as many for the front)
#define UI_PAGE_CURL_FRONT_DARK .62f      // the lifting front at its steepest
#define UI_PAGE_CURL_ROLL_DARK .80f       // the back where it rolls over, before it lies flat
#define UI_PAGE_CURL_HIGHLIGHT .10f       // a thin light line near the top of the roll
#define UI_PAGE_CURL_HIGHLIGHT_AT .88f    // ... at this share of the half turn
#define UI_PAGE_CURL_BACK_R .88f          // the back of the sheet: its own paper colour in its own
#define UI_PAGE_CURL_BACK_G .84f          // shade, per channel: a little darker than the lit front, and a touch cooler
#define UI_PAGE_CURL_BACK_B .80f          // (blue kept a little more than the front's lamplight keeps it)
#define UI_PAGE_CURL_SPOT 12.0f           // the back's paper is sampled this far in from the sheet's corner (a blank spot)
#define UI_PAGE_CURL_BACK_RULES 110       // the back's ruled lines and margin: fainter than the front's
#define UI_PAGE_CURL_DROP 4.0f            // the flap's shadow on the sheet beneath: offset down-right (two soft layers)...
#define UI_PAGE_CURL_DROP_ALPHA 34        // ...each this dark, gone at rest
#define UI_PAGE_CURL_SHADOW_W 30.0f       // the flap's shadow on the page beneath, from the fold outward
#define UI_PAGE_CURL_SHADOW_ALPHA 128     // ... strongest at the fold, gone at rest
#define UI_PAGE_CURL_REVEAL_ALPHA 44     // the revealed page under the flap, a little darker while it turns
// The back of the page (Room only): plain, a few marks, or a whole-back doodle collage drawn in ink over the app's own
// rules (assets/gfx/page_backs, 302 x 191; DOODLE-FORMAT in the page-flip report folder). Each turn picks a kind by
// these weights, then one back of it; never the same back twice running.
#define UI_PAGE_BACK_WEIGHT_BLANK 3
#define UI_PAGE_BACK_WEIGHT_LIGHT 2
#define UI_PAGE_BACK_WEIGHT_COLLAGE 5
#define UI_PAGE_BACK_LIGHTS 4             // at most this many nearly blank backs (page_back_l01.t3x ...)
#define UI_PAGE_BACK_COLLAGES 12          // ... and collages (page_back_c01.t3x ...)
#define UI_PAGE_BACK_INK_ALPHA 120        // pencil on paper, not a sticker
#define UI_QR_QUIET 4
#define UI_QR_BORDER (UI_QR_QUIET * 2)
#define UI_ROOM_QR_FOOT (UI_CARD_FOOT_MARGIN * 2)
#define UI_PC_ROOM_FRAME_EDGES (2 * UI_PC_CC_FRAME)
#define UI_PC_ROOM_ALERT_LINES 3
#define UI_ROOM_CARD_END_GAP (UI_CARD_FOOT_MARGIN + UI_CARD_SHADOW + UI_PAPER_MARGIN_GAP)
// The Room game card (shelf_card.c, components/shelf_card.inc), on the sheet's rules (card coordinates):
// the row's games drawn as one-line ink bars standing on the second ruled line, the selected game's play time
// and last day on the next two lines, and thumb-index letter tabs cut
// into the sheet's right edge (the current letter's tab inked and standing out).
#define UI_ROOM_TAB_W 39                                    // a tab, to the sheet's right edge
#define UI_ROOM_TAB_H 23                                    // seven tabs fill the body under the rule
#define UI_ROOM_TAB_X (UI_CARD_X + UI_CARD_W - UI_ROOM_TAB_W)
#define UI_ROOM_TAB_Y (UI_ROOM_CARD_ROWS_Y + UI_CARD_FOOT_MARGIN)
#define UI_ROOM_TAB_RAISE 7                                 // the current letter's tab stands out this far
#define UI_ROOM_TAB_GAP 1                                   // the cut between two tabs
#define UI_ROOM_TAB_LEFT (UI_ROOM_TAB_X - UI_ROOM_TAB_RAISE) // the tab column (touch) starts at a raised tab's edge
#define UI_ROOM_TAB_BOTTOM (UI_ROOM_TAB_Y + UI_LETTERS_SHOWN * UI_ROOM_TAB_H)
#define UI_ROOM_LETTER_SIZE .55f                            // a tab's letter, in the title's face
#define UI_ROOM_TITLE_CAP 26.0f                             // the title face's capitals per unit of text size
#define UI_ROOM_SKETCH_X UI_CARD_TEXT_X                     // the bars start at the text column
// The title: one line along the red rule, its own size down to the title floor, scrolling inside this box when it
// is longer still (ui_marquee.h). Nothing under it moves.
#define UI_ROOM_TITLE_W1 (UI_CARD_X + UI_CARD_W - UI_CARD_RIGHT - UI_CARD_TEXT_X)
#define UI_ROOM_SKETCH_W (UI_ROOM_TAB_LEFT - UI_PAPER_MARGIN_GAP - UI_ROOM_SKETCH_X)
#define UI_ROOM_SKETCH_FLOOR (UI_ROOM_CARD_RULE_Y + 2 * UI_CARD_ROW)   // the bars' feet: the second ruled line
#define UI_ROOM_SKETCH_TALL (UI_CARD_ROW - UI_PAPER_RULE_PX)          // the tallest bar ends under the line above
#define UI_ROOM_SKETCH_SHORT .55f                           // the shortest box's bar, of the tallest's
#define UI_ROOM_SKETCH_PLANK 2                              // the floor line's ink
#define UI_ROOM_SKETCH_SLACK 3                              // a touch this far past the bars' ends still picks
#define UI_ROOM_SKETCH_PENCIL 110                           // the other games' bars: light pencil (alpha)
#define UI_ROOM_SHELF_STRIP_Y (UI_ROOM_SKETCH_FLOOR - UI_CARD_ROW)    // the bars' touch band
#define UI_ROOM_SHELF_STRIP_H (UI_CARD_ROW + UI_ROOM_SKETCH_PLANK + UI_CARD_FOOT_MARGIN)
#define UI_ROOM_FACTS_Y (UI_ROOM_SKETCH_FLOOR + UI_CARD_ROW)          // "Played ..." on the next line, "Last played ..." under it
#define UI_ROOM_FACTS_W (UI_ROOM_SKETCH_W)
#define UI_ROOM_NOTE_Y (UI_ROOM_FACTS_Y + 2 * UI_CARD_ROW)        // a notice or the L/R hint: under the facts, never over them
#define UI_ROOM_FACTS_MAX 64
#define UI_CLOCK_EARLIEST 1298937600                       // 2011-03-01: an earlier date is an unset 3DS clock
#define UI_ROOM_CARD_STAMP_X 104                            // the FAVORITE stamp: lower left
#define UI_ROOM_CARD_STAMP_Y (UI_ROOM_FACTS_Y + 3 * UI_CARD_ROW)
#define UI_ROOM_CARD_STAMP_HALF 14                          // the stamp's half height (the scene draws it, turned)
#define UI_CARD_NOTICE_LINE (UI_CARD_Y + UI_CARD_H - UI_CARD_FOOT_MARGIN)   // the notice's baseline, inside the card; the rows keep their grid
// The selection highlighter (ui_mark.h): a yellow marker stroke multiplied over the paper, from a little left
// of the row's text to a little past it (or past the value's arrow), on the text's x-height.
#define UI_MARK_BEFORE 4              // starts this far left of the label
#define UI_MARK_AFTER 6               // and ends this far past the text
#define UI_MARK_MIN_W 44              // never shorter than its cap and tail (a two-letter label)
#define UI_MARK_ABOVE 13              // the quads from line - 13 ...
#define UI_MARK_HEIGHT 17             // ... 17 px down: the ink about 15 px tall around the capitals
#define UI_MARK_DRAW_S .1f            // drawn left to right in this time when the selection moves
#define UI_MARK_YELLOW_R 255          // marker yellow, multiplied at UI_MARK_STRENGTH: card paper -> (243, 203, 73)
#define UI_MARK_YELLOW_G 214
#define UI_MARK_YELLOW_B 30
#define UI_MARK_STRENGTH .72f
#define UI_CRT_SHINE 58               // glass reflection in the top left corner
#define UI_CRT_SHINE_ALPHA 22
#define UI_CARD_SCROLLBAR_W 2

#define UI_MOTION_CLOCK_HZ 1000

/* Shared play-panel presentation. */
#define UI_PLAY_BIT_ONE 1u
#define UI_PLAY_CLIP_EPSILON 0.0001f

/* Play control geometry: shared drawing and hit capture use these role tokens. */
#define UI_PLAY_CLUSTER_X 92
#define UI_PLAY_TOP 12
#define UI_PLAY_TILE_STEP 111
#define UI_PLAY_TILE_SIZE 105
#define UI_PLAY_CLUSTER_SIZE 216
#define UI_PLAY_EDGE_X 208
#define UI_PLAY_EDGE_W 100
#define UI_PLAY_EDGE_H 102
#define UI_PLAY_SECOND_Y 126
#define UI_PLAY_RAIL_LEFT 12
#define UI_PLAY_RAIL_RIGHT 252
#define UI_PLAY_RAIL_TOP 64
#define UI_PLAY_RAIL_SECOND 128
#define UI_PLAY_RAIL_W 56
#define UI_PLAY_RAIL_H 48
#define UI_PLAY_RAIL_SINGLE_H 112
#define UI_PLAY_MENU_X 0
#define UI_PLAY_MENU_MIRROR_X 238
#define UI_PLAY_MENU_W 82
#define UI_PLAY_MENU_H 40
#define UI_PLAY_DETAIL_FPS_MODE 2
#define UI_PLAY_DETAIL_MENU_X 125
#define UI_PLAY_DETAIL_MENU_Y 184
#define UI_PLAY_DETAIL_MENU_W 70
#define UI_PLAY_DETAIL_MENU_H 30
#define UI_PLAY_DETAIL_TEXT_X 142
#define UI_PLAY_DETAIL_TEXT_Y 191
#define UI_PLAY_STATS_X 12
#define UI_PLAY_STATS_MIRROR_X 246
#define UI_PLAY_STATS_Y 184
#define UI_PLAY_STATS_W 62
#define UI_PLAY_STATS_H 40
#define UI_PLAY_STATS_FOOTER_Y 218
#define UI_PLAY_STICK_CENTER_X 200
#define UI_PLAY_STICK_CENTER_Y 120
#define UI_PLAY_STICK_HOLE_SQUARED 3600
#define UI_PLAY_STICK_CAPTURE_SQUARED 2500
#define UI_PLAY_STICK_DEAD_SQUARED 16
#define UI_PLAY_STICK_RANGE_SQUARED 961
#define UI_PLAY_STICK_RANGE 31.0f

#define UI_PLAY_BOTTOM (UI_PLAY_TOP+UI_PLAY_CLUSTER_SIZE)

/* Menu and wordmark roles; hit capture and rendering share the menu frame. */
#define UI_PLAY_MENU_Y 0
#define UI_PLAY_MENU_LABEL_INSET 12
#define UI_PLAY_MENU_LABEL_Y 22
#define UI_PLAY_MENU_LABEL_SIZE 11
#define UI_PLAY_MENU_LABEL_SPACING 1.5f
#define UI_PLAY_MENU_ICON 14          // the menu button's pause mark
#define UI_PLAY_ICON_SCALE 1.2f       // an action icon (FF, rewind) for a slot's mark size
#define UI_PLAY_LABEL_PX 23.0f        // a slot's word mark: the 30 px-cell size whose capitals draw 10-11 px (13 drew 6)
#define UI_PLAY_LABEL_PAD 6           // the word's room inside its slot, each side
#define UI_PLAY_LABEL_DROP .24f       // the baseline under the slot's centre (half a capital), in label sizes
#define UI_PLAY_MENU_STRIPE_Y 27
#define UI_PLAY_MENU_STRIPE_STEP 11
#define UI_PLAY_MENU_STRIPE_W 9
#define UI_PLAY_MENU_STRIPE_H 2
#define UI_PLAY_MENU_STRIPES_MIRROR_INSET 28
#define UI_PLAY_WORDMARK_X 12
#define UI_PLAY_WORDMARK_MIRROR_X 246
#define UI_PLAY_WORDMARK_Y 214
#define UI_PLAY_WORDMARK_STRIPE_Y 220
#define UI_PLAY_WORDMARK_STRIPE_STEP 16
#define UI_PLAY_WORDMARK_STRIPE_W 14

#define UI_PLAY_NOTICE_X 12
#define UI_PLAY_NOTICE_Y 64
#define UI_PLAY_NOTICE_W 296
#define UI_PLAY_NOTICE_H 112
#define UI_PLAY_NOTICE_TEXT_X 24
#define UI_PLAY_NOTICE_TEXT_Y 80
#define UI_PLAY_NOTICE_TEXT_W 272

// Scanning surfaces: theme-independent black and white, four quiet modules.
#define UI_COLOR_QR_WHITE 0xffffffffu
#define UI_COLOR_QR_BLACK 0xff000000u
// Shared settings provenance marks and scope tag, independent of theme color.
#define UI_SOURCE_Z 0.7f
#define UI_SOURCE_RADIUS 4
#define UI_SOURCE_DOT 1.5f
#define UI_SOURCE_STROKE 2
#define UI_SETTINGS_TAG_X 282
#define UI_SETTINGS_TAG_Y 28
#define UI_TEXT_UTF8_MASK 0xc0
#define UI_TEXT_UTF8_CONT 0x80

// The channel on the scope's glass, centred on the room file's label strip ("slabel" anchor, projected; it was
// drawn from y 132 down, below the strip). It may run UI_SETTINGS_SCOPE_SPAN strips wide (the glass is wider
// there); the fixed values only when the anchor is not on screen.
#define UI_SETTINGS_SCOPE_X 167
#define UI_SETTINGS_SCOPE_Y 127       // the line's centre
#define UI_SETTINGS_SCOPE_W 78
#define UI_SETTINGS_SCOPE_SPAN 1.6f
#define UI_SETTINGS_SCOPE_MAX_W 130     // but never wider than the glass's dark face ("Game Boy Advance · Picture" ran off it)
#define UI_SETTINGS_SCOPE_SIZE .44f   // top screen: shrinks to UI_FONT_CONTEXT to fit (was .3)
#define UI_COLOR_SCOPE_PHOSPHOR 0xffa5f09a

// One screen-depth information line along the top screen's bottom edge.
#define UI_NOTICE_HEIGHT 26
#define UI_NOTICE_TOP (UI_SCREEN_HEIGHT-UI_NOTICE_HEIGHT)
#define UI_NOTICE_INSET 12
#define UI_NOTICE_TEXT_INSET 2
#define UI_NOTICE_RULE 1
#define UI_NOTICE_FADE 20
#define UI_NOTICE_LEFT 0
#define UI_TEXT_ALIGN_LEFT 0
#define UI_NOTICE_TEXT_WIDTH (UI_TOP_SCREEN_WIDTH-UI_NOTICE_INSET*2)
#define UI_NOTICE_ACCENT 3
#define UI_NOTICE_SIGNAL_BARS 3
#define UI_NOTICE_SIGNAL_BAR 4       // the offline signal: three bars, each this much taller than the last
#define UI_NOTICE_SIGNAL_WIDTH 4
#define UI_NOTICE_SIGNAL_STEP 7
#define UI_NOTICE_SIGNAL_PAD 5       // from the footer's bottom edge
#define UI_NOTICE_SIGNAL_OVER 3      // the strike runs this far past the bars
#define UI_NOTICE_SIGNAL_STRIKE 2
#define UI_LOOK_ZERO 0
#define UI_LOOK_HALF .5f
#define UI_COLOR_BITS 32              // a packed colour: four channels
#define UI_COLOR_CHANNEL_BITS 8
#define UI_COLOR_CHANNEL_MAX 255
#define UI_LOOK_ONE 1
#define UI_LOOK_TWO 2
#define UI_LOOK_THREE 3
// List presentations share these dimensions at native screen resolution.
#define UI_LOOK_TOP_Z .1f
#define UI_LOOK_PANEL_Z .4f
#define UI_LOOK_MARK_Z .5f
#define UI_LOOK_IMAGE_Z .6f
#define UI_LOOK_TOP_CENTER 200
#define UI_LOOK_TOP_INSET 10
#define UI_LOOK_TOP_TEXT_WIDTH 380
#define UI_LOOK_TITLE_Y 150
#define UI_LOOK_TITLE_LINES 2
#define UI_LOOK_TITLE_STEP 19
#define UI_LOOK_TITLE_SIZE .8f
#define UI_LOOK_PLAYED_Y 193
#define UI_LOOK_PLAYED_SIZE .7f
#define UI_LOOK_COVER_Y 24
#define UI_LOOK_COVER_SIZE 124
#define UI_LOOK_SIDE_Y 50
#define UI_LOOK_SIDE_SIZE 96
#define UI_LOOK_COVER_STEP 112
#define UI_LOOK_PICTURE_W 180
#define UI_LOOK_PICTURE_H 135
#define UI_LOOK_PICTURE_TEX 256
#define UI_LOOK_PICTURE_ROWS 192
#define UI_LOOK_ICON_SIZE 64
#define UI_LOOK_WAIT_Y 0.77f
#define UI_LOOK_WAIT_STEP 10
#define UI_LOOK_WAIT_RADIUS 3
#define UI_LOOK_WAIT_HOLE 2
#define UI_LOOK_WAIT_HOLE_Z .51f
#define UI_LOOK_ICON_Y 90
#define UI_LOOK_PICTURE_ICON 110        // PSX3D's own picture of a place, on the top screen
#define UI_LOOK_TILE_X 8
#define UI_LOOK_TILE_Y 8
#define UI_LOOK_TILE_W 304
#define UI_LOOK_TILE_GAP 6
#define UI_LOOK_HOME_ROW_H 34
#define UI_LOOK_HOME_ROW_GAP 4
#define UI_LOOK_HERO_H 76
#define UI_LOOK_MAIN_H 60
#define UI_LOOK_SMALL_H 38
#define UI_LOOK_TILE_INSET 12
#define UI_LOOK_TILE_TEXT_Y 7
#define UI_LOOK_TILE_TEXT_SIZE .7f
#define UI_LOOK_TILE_SUB_Y 29
#define UI_LOOK_TILE_SUB_SIZE .7f
#define UI_LOOK_THUMB_W 88
#define UI_LOOK_THUMB_H 66
#define UI_LOOK_THUMB_GAP 10
#define UI_LOOK_BORDER 1
#define UI_LOOK_FOCUS_EDGE 4
#define UI_LOOK_FOOTER_GLYPH_Y 202
#define UI_LOOK_FOOTER_WORD_Y 219
#define UI_LOOK_FOOTER_FONT .7f
#define UI_LOOK_FOOTER_WIDTH 320
#define UI_LOOK_FOOTER_INSET 4
#define UI_LOOK_LIST_X 2
#define UI_LOOK_LIST_W 314
#define UI_LOOK_EMPTY_Y 74
#define UI_LOOK_NOTICE_Y 178
#define UI_LOOK_NOTICE_H 22
#define UI_LOOK_NOTICE_TIME 3
#define UI_LOOK_COVER_DIM .45f

#define UI_LOOK_OUT_THRESHOLD .002f

#define UI_LOOK_NO_NEIGHBOR (-2)

/* The list looks share these tile and footer bounds. */
#define UI_LOOK_FOOTER_ICON_DY 10
#define UI_LOOK_FOOTER_ICON_SIZE 16
#define UI_LOOK_FOOTER_KEY_SIZE .5f
#define UI_LOOK_STACK_CENTER 22
#define UI_LOOK_STACK_STEP 12
#define UI_LOOK_STACK_TOP 5
#define UI_LOOK_STACK_SIZE 44
#define UI_LOOK_STACK_RESERVE 84

#define UI_LOOK_STRIP_Y 4
#define UI_LOOK_STRIP_H 12
#define UI_LOOK_STRIP_INSET 2

#define UI_LOOK_ROW_INSET 12
#define UI_LOOK_ROW_INSETS 24
#define UI_LOOK_SELECTED_INDENT 8
#define UI_LOOK_VALUE_PAD 16
#define UI_LOOK_VALUE_INSET 8
#define UI_LOOK_TEXT_EM 30
#define UI_LOOK_SECTION_RISE 2
#define UI_LOOK_RULE_Z (UI_Z_TEXT + UI_Z_STEP)
#define UI_LOOK_RULE_COLORS 4
#define UI_LOOK_RULE_STEP 10
#define UI_LOOK_RULE_WIDTH 8
#define UI_LOOK_RULE_HEIGHT 1
#define UI_LOOK_RULE_BOTTOM 4
#define UI_LOOK_RULE_TAIL 54
#define UI_LOOK_RULE_TAIL_INSET 66
#define UI_LOOK_RULE_GAP 2            // between the rule's color strokes
#define UI_LOOK_HEAD_STROKE 16        // a title's rule: four 16 x 2 strokes (PSX3D v0.5.2 menu header)
#define UI_LOOK_HEAD_RULE_H 2
#define UI_LOOK_BAR_ICON_Y 211.0f     // a list look's bar: the icon over its word
#define UI_LOOK_BAR_ICON_R 11        // PSX3D v0.5.2's size for its drawn icons (the other themes' glyphs are made 1:1)
#define UI_LOOK_BAR_WORD_Y 219
#define UI_PICKER_ICON_X 293          // the theme picker's sun / moon, where a row's value goes
#define UI_PICKER_ICON_SIZE 24
#define UI_LOOK_SCROLL_X 315          // the list's scroll mark (PSX3D v0.5.2)
#define UI_LOOK_SCROLL_W 3

#define UI_LOOK_SCROLL_X 315          // the list's scroll mark (PSX3D v0.5.2)
#define UI_LOOK_SCROLL_W 3

#define UI_CARD_TILT -.012f           // every Room card lies turned this much about its middle (the desk card's angle)
#define UI_LOOK_HEAD_GAP 4            // a list look's title stands this far over its rule
#define UI_ROOM_LIST_PAD 6           // a list look's selection reaches this far past the row's text
#define UI_SEARCH_RIGHT 28
#define UI_SEARCH_LEFT 8
#define UI_SEARCH_RADIUS 9
#define UI_SEARCH_FIELDS 3
#define UI_SHELF_PAGE 5               // L / R in a list not sorted A to Z: this many games
#define UI_LETTERS_SHOWN 7            // the Room card: a window of letters round the current one (the list themes show all)


#define UI_LETTERS_DIM_ALPHA 96       // a letter without games
#define UI_ROOM_LETTER_DIM .35f      // the Room card: a letter without games
#define UI_LOOK_TILE_LINE 18          // a home tile's lines
#define UI_LOOK_TILE_ICON 20          // a home tile's place icon
#define UI_PC_STRAIGHT 0.0f           // the list themes' postcards: no tilt, no slant
#define UI_VERSION_CHARS 32           // "v" and a version such as 0.9.4.18
#define UI_BROWSER_INTRO "Version %s - Pick the folder that holds your games."   // the games-folder page's first line
#define UI_BROWSER_INTRO_CHARS (UI_VERSION_CHARS + sizeof(UI_BROWSER_INTRO))
#define UI_BROWSER_INTRO_WIDTH (UI_TOP_SCREEN_WIDTH - 2 * UI_BROWSER_LEFT)   // shrinks to fit, never cut

// Drawings on the pages (doodle.c, components/doodle.inc): the player's pencil lies between the paper and the writing.
// Draw ink after the entire selection, closer than its edge but behind type and controls.
#define UI_CARD_Z_DOODLE .35f
#define UI_LIST_Z_DOODLE .58f
#define UI_CARD_Z_DOODLE_R15 .22f
#define UI_DOODLE_ALPHA_ROOM 120      // the pencil on paper: the page's ink at this strength
#define UI_DOODLE_ALPHA_LIST 105      // the list looks: a light pencil on the dark page
#define UI_DOODLE_TILE_W 256          // the layer: a 256 and a 64 wide A8 texture of 256 rows, BAR_TOP rows used
#define UI_DOODLE_TILE2_W 64
#define UI_DOODLE_TEX_H 256
#define UI_DOODLE_TEX_BOTTOM (1.0f - (float)BAR_TOP / UI_DOODLE_TEX_H)
#define UI_DOODLE_INSET 2.0f          // the pencil stays this far inside the sheet (the Room) or above the bar
#define UI_DOODLE_PEN_CX 297.0f       // the pencil button: the sheet's top-right corner, free on every page
#define UI_DOODLE_PEN_CY 17.0f
#define UI_DOODLE_PEN_RIGHT_INSET 20.0f // on the Round 15 screens with the rail right, the pencil stands this far inside the page's right edge (the rail takes the corner)
#define UI_DOODLE_PEN_SIZE 20.0f      // its length, tip to end
#define UI_DOODLE_PEN_HIT_X 19        // half the tap box round it: 38 wide, and only 21 tall, so it ends above the first row,
#define UI_DOODLE_PEN_HIT_Y 10        // the letter strip and the letter tabs (tests/doodle checks it)
#define UI_DOODLE_PEN_ALPHA 140       // the button's pencil grey: darker than a drawing, so it is found
#define UI_DOODLE_PEN_TILE 13.0f      // drawing: the button is a dark tile this far round the pencil's middle
#define UI_DOODLE_DIAG .7071f         // the pencil lies from lower left (its point) to upper right
#define UI_DOODLE_PEN_W .16f          // half its width, of its length
#define UI_DOODLE_PEN_CONE .3f        // the sharpened wood, of its length
#define UI_DOODLE_PEN_POINT .12f      // the graphite
#define UI_DOODLE_PEN_BAND .8f        // the metal band
#define UI_DOODLE_PEN_BAND_W 1.0f
#define UI_DOODLE_PEN_WOOD 110        // the wood's strength against the pencil's
#define UI_DOODLE_TOOL_SIZE 15.0f     // the tray: a pencil this long, nudged up and left of the tab's middle ...
#define UI_DOODLE_TOOL_NUDGE 3.0f
#define UI_DOODLE_SAMPLE_X0 -1.0f     // ... with the line it draws under it
#define UI_DOODLE_SAMPLE_X1 11.0f
#define UI_DOODLE_SAMPLE_Y 8.0f
#define UI_DOODLE_SAMPLE_SOFT 3.0f
#define UI_DOODLE_SAMPLE_SHARP 1.0f
#define UI_DOODLE_ERASER_L 16.0f      // the tray's eraser: a block along the same slant, its sleeve half filled
#define UI_DOODLE_ERASER_W 4.5f
#define UI_DOODLE_LINE 1.5f
#define UI_DOODLE_TRAY_DIM .6f        // a tray tool not chosen: the bar's own ink for an unlit tab
#define UI_DOODLE_UNDO_R 6.0f        // the tray's undo arrow: its arc, its head, its steps
#define UI_DOODLE_UNDO_HEAD 3.0f
#define UI_DOODLE_UNDO_STEPS 8
#define UI_DOODLE_UNDO_NUDGE 13.0f    // left of the tab's middle: the Y glyph stands on its right
#define UI_DOODLE_PI 3.14159265f

// Home Menu forwarder top-screen preview and camera crop guide (components/forwarder_media.inc).
#define UI_FW_PREVIEW_TEX_W 512.0f
#define UI_FW_PREVIEW_TEX_H 256.0f
#define UI_FW_PREVIEW_GUIDE_W 320.0f
#define UI_FW_PREVIEW_GUIDE_H 240.0f
#define UI_FW_PREVIEW_BOX_MAX 180.0f
#define UI_FW_PREVIEW_HALF 0.5f
#define UI_FW_PREVIEW_UV_ZERO 0.0f
#define UI_FW_PREVIEW_UV_ONE 1.0f
#define UI_FW_PREVIEW_MAT_PAD 4.0f
#define UI_FW_PREVIEW_MAT_DOUBLE 8.0f
#define UI_FW_PREVIEW_MAT_ALPHA 220
#define UI_FW_PREVIEW_MAT_Z 0.4f
#define UI_FW_PREVIEW_IMG_Z 0.5f
#define UI_FW_PREVIEW_GUIDE_Z 0.6f
#define UI_FW_PREVIEW_GUIDE_RATIO 0.72f
#define UI_FW_PREVIEW_GUIDE_LINE 2.0f
#define UI_FW_PREVIEW_GUIDE_ALPHA 210
#define UI_FW_PROGRESS_INDET (-1)

// Theme picker optional preview thumbnail (160x120 scaled to compact card in the picker corner).
#define UI_THEME_PREVIEW_W 96.0f
#define UI_THEME_PREVIEW_H 72.0f
#define UI_THEME_PREVIEW_X (UI_BOTTOM_SCREEN_WIDTH_F - UI_THEME_PREVIEW_W - UI_CARD_RIGHT)
#define UI_THEME_PREVIEW_Y (BAR_TOP - UI_THEME_PREVIEW_H - UI_CARD_FOOT_MARGIN)
#define UI_THEME_PREVIEW_PAD 2.0f
#define UI_THEME_PREVIEW_Z 0.62f
