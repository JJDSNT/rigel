#ifndef RIGEL_KEYBOARD_H
#define RIGEL_KEYBOARD_H

#include <stdbool.h>

#include "rigel_types.h"

typedef struct RigelContext RigelContext;

/*
 * A key went down or up on the emulated keyboard.
 *
 * amiga_keycode: raw Amiga key code, 7 bits (0x00-0x77). Common values:
 *   0x20 = A, 0x45 = Esc, 0x44 = Return, 0x40 = Space, 0x59 = F10. See the
 *   Hardware Reference Manual, Appendix G. A key that is held must be reported
 *   once: the Amiga's keyboard does not repeat.
 *
 * The code goes to CIA-A over the keyboard's serial line. It arrives about half
 * a millisecond of emulated time later and raises PORTS (IPL 2). The next one
 * follows only when the program has answered with its pulse, as on hardware, so
 * several keys may be reported at once. Returns false when 32 are waiting.
 */
bool rigel_keyboard_inject(RigelContext *ctx, rigel_u8 amiga_keycode, bool pressed);

#endif
