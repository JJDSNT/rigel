#ifndef RIGEL_DENISE_VIDEO_H
#define RIGEL_DENISE_VIDEO_H

#include "rigel_denise_types.h"

bool rigel_denise_get_video_desc(const RigelContext *ctx, rigel_denise_video_desc_t *desc);
bool rigel_denise_get_current_scanline(const RigelContext *ctx, rigel_denise_scanline_t *scanline);
bool rigel_get_frame(const RigelContext *ctx, rigel_frame_t *frame);

/* The last completed frame as a monitor shows it: always the same lines and
 * columns, borders included, whatever the program does with the display
 * window, and always RIGEL_PIXEL_RGBA8888 in high resolution pixels (a low
 * resolution line has each pixel twice). Row 0 is raster line 26; a PAL frame
 * has 286 rows of 768 pixels. The flags and the delta are those of
 * rigel_get_frame: bit n of dirty_lines is raster line n, which is row n - 26
 * here. Valid until the next rigel_step. */
bool rigel_get_raster_frame(const RigelContext *ctx, rigel_frame_t *frame);
/* Returns false, and leaves `frame` alone, when Rigel was built with
 * RIGEL_ENABLE_RASTER_FRAME=0. */

/* Fill `out` with pixel data for raster line y (0–311 PAL, 0–261 NTSC).
 * `pixels_rgba` points into the internal frame buffer — valid until the next
 * rigel_step that advances past the start of the following frame.
 * Returns false if ctx/out is NULL or y is out of range. */
bool rigel_get_scanline(const RigelContext *ctx, rigel_u16 y, rigel_denise_scanline_t *out);

#endif
