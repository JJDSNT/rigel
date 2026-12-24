#ifndef RIGEL_SERIAL_H
#define RIGEL_SERIAL_H

#include <stdbool.h>

#include "rigel_types.h"

typedef struct RigelContext RigelContext;

/* One word as the program sent it. */
typedef struct rigel_serial_word {
    rigel_cycle_t time; /* colour clocks, when its last bit had been sent */
    rigel_u16 word;     /* as written to SERDAT: data, then the stop bits */
    rigel_u8 bits;      /* bit times it took, with the start bit */
} rigel_serial_word_t;

/*
 * Moves up to max_words sent words to out, oldest first, and returns how many.
 * Rigel keeps 1024. Newer ones are then lost and counted: at 31250 baud that is
 * a third of a second, at the fastest rates much less.
 */
rigel_u32 rigel_serial_read_tx(RigelContext *ctx, rigel_serial_word_t *out, rigel_u32 max_words);

/* Words lost since the last reset because nobody read them. */
rigel_u32 rigel_serial_tx_lost(const RigelContext *ctx);

/*
 * Sends words to the program, one after the other, at the rate and length that
 * SERPER sets: the lowest 8 or 9 bits are data. A program that is too slow gets
 * an overrun, as on hardware. Returns how many were accepted; 256 may wait.
 */
rigel_u32 rigel_serial_write_rx(RigelContext *ctx, const rigel_u16 *words, rigel_u32 count);

/*
 * Inject a byte into Paula's serial receive buffer (simulates incoming RS-232).
 * It arrives at once, whatever SERPER says; rigel_serial_write_rx() keeps to it.
 * Raises INTREQ RBF (IRQ level 5).
 */
void rigel_serial_receive_byte(RigelContext *ctx, rigel_u8 byte);

/*
 * Returns true if at least one sent word is waiting to be read
 * (the Amiga has transmitted a byte via SERDAT).
 */
bool rigel_serial_tx_available(const RigelContext *ctx);

/*
 * The low byte of the oldest sent word, for hosts that need no more.
 * Returns false if there is none.
 */
bool rigel_serial_pop_tx_byte(RigelContext *ctx, rigel_u8 *byte_out);

/*
 * Enable or disable instant TX mode. When enabled, bytes written to SERDAT
 * are queued immediately without waiting for baud-rate timing. Useful for
 * simulation hosts that do not emulate real-time serial baud rates.
 */
void rigel_serial_set_tx_instant(RigelContext *ctx, bool enabled);

#endif
