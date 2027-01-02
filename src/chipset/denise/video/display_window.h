#ifndef RIGEL_DENISE_DISPLAY_WINDOW_H
#define RIGEL_DENISE_DISPLAY_WINDOW_H

#include "denise/denise_state.h"

void rigel_denise_display_window_reset(rigel_denise_video_state_t *video);
void rigel_denise_display_window_update(RigelDenise *denise);

/* Where the registers put the window now: columns in low resolution pixels,
 * lines as the beam counts them. The stops are the first position outside. */
typedef struct rigel_denise_window {
    rigel_u16 hstart, hstop;
    rigel_u16 vstart, vstop;
} rigel_denise_window_t;

rigel_denise_window_t rigel_denise_display_window_now(const RigelDenise *denise);

/* Takes both flip-flops over line y, which the beam has just finished, and
 * says whether that line was inside the vertical window. */
bool rigel_denise_display_window_line(RigelDenise *denise, rigel_u16 y);

#endif
