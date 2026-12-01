/* The shelf's box rules that need no screen: the name a box prints, how the camera
 * frames a box in the hands, how a cover picture sits on a box's front and how a long title is set on a
 * spine. Every system's boxes go through these; none of them knows a system (tests/shelf_frame). */
#ifndef SHELF_FRAME_H
#define SHELF_FRAME_H
#include <stddef.h>
#include "bb_system.h"

/* A game's name as its box prints it. The library's name is a file name: its type is taken off when it is one of
 * the system's own (`types`: ".gb", ...; NULL none), then the dump sets' tags from its end, one bracket group at
 * a time and only while the group is recognised as a tag: regions and languages ("(USA, Europe)", "(En,Fr,De)"),
 * revisions and versions ("(Rev 1)", "(v1.1)", "(Beta)", "(Proto)", "(Disc 2)"), set notes ("(SGB Enhanced)",
 * "(GB Compatible)", "(Unl)"), flags in square brackets ("[!]", "[b1]"). Any other bracket is part of the name and
 * stays ("Donkey Kong (1994)"), and so does a "." that is no file type ("Super Mario Bros.", "Vol.2").
 * ", The" goes in front. In place; a name that would be left empty is kept as it is. */
void shelf_frame_title(char *title, size_t cap, const char *const *types);

/* A box in the hands. The hands' clips are made for one box size (clip_thw: thickness, height, width, mm).
 * A box that is taller or wider than the clip's would leave the picture, so the clip's camera moves away from the
 * case by the factor a larger cover needs: the box then stands in the frame exactly as the clip's own box does.
 * 1 for a box no larger than the clip's (the camera stays as made). Thickness never moves the camera. */
float shelf_frame_scale(const float box_thw[3], const float clip_thw[3]);
/* The clip's camera (position, look-at) moved away from the case's foot (pivot) by that factor. */
void shelf_frame_rig(float cam[6], const float pivot[3], float k);

/* A cover picture on a box's front, never stretched: the part of the picture (a sub-rectangle of its own
 * left/top/right/bottom, any orientation) with the front's proportions, centred. A picture of the front's
 * own proportions is returned whole. */
void shelf_frame_cover(float rect[4], float picture_w, float picture_h, float front_w, float front_h);

/* Spine prints a shelf needs at once: no more than its boxes, than `most`, or than the boxes one cubby
 * (`cubby` mm inside) can show of the shelf's thinnest box (`thinnest` mm) plus the one in the hands and the
 * next ones along. Thick boxes then keep their full-size prints instead of sharing a squeezed atlas. */
int shelf_frame_cells(int boxes, float thinnest, float cubby, int most);

/* A title set down a spine, never cut: every letter of it is in the lines, in order. One line, or two when that
 * gives larger letters (shelf_frame_title_lines); a line too long for `len` goes smaller down to 10 px and is then
 * squeezed along the spine as far as it needs. `across`: the spine's width in px; `most`: the largest letters its
 * print takes; `mid`, `y0`, `len`: the middle and the span along the spine the title may use. Each line: its
 * text, letter size, squeeze (1 = none), where it starts along the spine and its offset across it from the
 * spine's middle (toward the back cover positive), its width as set. Returns the lines (0: no title). */
typedef float (*shelf_frame_measure)(void *ctx, const char *text, float px);   /* the text's width at px */
typedef struct { char text[BB_TITLE_LEN]; float px, squeeze, start, across, width; } shelf_frame_line;
typedef struct { int lines; shelf_frame_line line[2]; } shelf_frame_set;
int shelf_frame_title_set(const char *title, float mid, float y0, float len, float across, float most,
                          shelf_frame_measure measure, void *ctx, shelf_frame_set *out);

/* A title on a narrow jewel-case spine: always one line, in letters as tall as the spine allows (`most`, and no more
 * than the spine's width `across` less a pixel each side), `track` px between letters (not scaled). A line too long
 * for `len` is first narrowed along the spine down to `narrow` (1: never), then made smaller down to `least` px.
 * A "Name - Subtitle" still too long then prints its name alone, set the same way; past that the line is narrowed as
 * far as it needs. Never an ellipsis, never part of a word. Returns 1 (0: no title). */
int shelf_frame_jewel_title_set(const char *title, float mid, float y0, float len, float across, float most, float least,
                                float narrow, float track, shelf_frame_measure measure, void *ctx, shelf_frame_set *out);

/* A title on a jewel spine in a bitmap face with a few fixed sizes (`sizes`, 0 the largest): the whole title at the
 * largest size that fits `len`; else its name before " - " at the largest size that fits; else the shorter of the two
 * at the smallest size, narrowed along the spine as far as it needs. Never an ellipsis, never part of a word. The
 * line's px is the size's index. Returns 1 (0: no title). */
typedef float (*shelf_frame_step_measure)(void *ctx, const char *text, int size);   /* the text's width at a size */
int shelf_frame_jewel_steps_set(const char *title, float mid, float y0, float len, int sizes,
                                shelf_frame_step_measure measure, void *ctx, shelf_frame_set *out);

/* A title down a spine, never cut, in the largest letters the spine gives it: 1 line, or 2 when the spine has
 * room for two lines of `two_px` (`across` px wide) and two lines end with letters clearly larger (15 %) than
 * the one line made smaller to fit `along`. `width` is the whole title's width at `px`, the one-line size. */
int shelf_frame_title_lines(const char *title, float width, float px, float along, float across, float two_px);
/* Where a two-line title breaks: the index of the space that leaves the two lines nearest in length, -1 none.
 * A " - " between a name and its subtitle is the break when one is as near the middle as any space: the first
 * line then ends before the dash. */
int shelf_frame_title_break(const char *title);
/* The second line of a title broken at `at`: what follows the space, without a dash that led it ("- Link's
 * Awakening" prints as "Link's Awakening": the line break says what the dash said). */
const char *shelf_frame_title_second(const char *title, int at);

#endif
