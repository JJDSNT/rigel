#ifndef RIGEL_CIA_KEYBOARD_H
#define RIGEL_CIA_KEYBOARD_H

#include <stdbool.h>
#include <stdint.h>

#include "cia/cia.h"

/*
 * The keyboard's side of its link to CIA-A (Hardware Reference Manual,
 * Appendix G). It sends one code, then waits until the program has pulsed the
 * data line by switching the CIA's serial port to output and back. Without
 * that within 143 ms it clocks out single 1 bits until the pulse comes, and
 * then sends $F9 and the same code again.
 *
 * Not modelled: the codes at power-up, $FA and the reset warning.
 */
enum { RIGEL_KEYBOARD_QUEUE = 32 };     /* a power of two */

typedef enum keyboard_state {
    KEYBOARD_IDLE = 0,
    KEYBOARD_SENDING,
    KEYBOARD_WAITING,       /* for the pulse */
    KEYBOARD_LOST_SYNC      /* the same, after the first 143 ms */
} keyboard_state_t;

typedef struct Keyboard {
    keyboard_state_t state;
    uint32_t remaining;     /* colour clocks, unless idle */
    uint8_t code;           /* on the wire or waiting: the up flag is bit 7 */
    uint8_t again;          /* to follow $F9 */
    bool resend;
    uint8_t queue[RIGEL_KEYBOARD_QUEUE];
    uint32_t written, read;
} Keyboard;

void keyboard_reset(Keyboard *keyboard);
/* False when the queue is full. */
bool keyboard_key(Keyboard *keyboard, uint8_t code);
void keyboard_step(Keyboard *keyboard, CIA *cia, uint32_t cycles);
/* The program switched CIA-A's serial port back from output to input. */
void keyboard_pulse(Keyboard *keyboard);
/* Colour clocks until a code arrives; 0xffffffff when none is on its way. */
uint32_t keyboard_cycles_to_next_event(const Keyboard *keyboard, const CIA *cia);

#endif
