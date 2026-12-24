#ifndef RIGEL_PAULA_SERIAL_H
#define RIGEL_PAULA_SERIAL_H

#include <stdbool.h>

#include "rigel/rigel_serial.h"
#include "rigel/rigel_types.h"

enum {
    RIGEL_PAULA_SERIAL_INTREQ_RBF = 0x0800u,
    RIGEL_PAULA_SERIAL_INTREQ_TBE = 0x0001u,
    RIGEL_PAULA_SERIAL_TX_SIZE = 1024,   /* sent words a host has not read; a power of two */
    RIGEL_PAULA_SERIAL_RX_SIZE = 256     /* words on their way in; a power of two */
};

typedef void (*rigel_serial_irq_raise_fn)(void *opaque, rigel_u16 mask);

typedef struct rigel_serial_irq_sink {
    void *opaque;
    rigel_serial_irq_raise_fn raise;
} rigel_serial_irq_sink_t;

typedef struct serial_state {
    rigel_serial_irq_sink_t irq;
    rigel_u64 time;             /* colour clocks, as the chipset counts them */

    rigel_u16 serper;
    rigel_u16 tx_buffer;
    bool tx_buffer_valid;

    rigel_u16 tx_shift_reg;
    bool tx_shift_busy;
    rigel_u32 tx_cycles_remaining;

    rigel_u16 rx_buffer;
    bool rx_buffer_full;        /* until RBF is cleared in INTREQ */
    bool overrun;
    bool rxd_level;

    bool tx_instant;

    rigel_serial_word_t tx[RIGEL_PAULA_SERIAL_TX_SIZE];
    rigel_u32 tx_written, tx_read;      /* run freely */
    rigel_u32 tx_lost;

    rigel_u16 rx[RIGEL_PAULA_SERIAL_RX_SIZE];
    rigel_u32 rx_written, rx_read;
    rigel_u32 rx_cycles_remaining;      /* of the word arriving now, or 0 */
} serial_state_t;

void serial_reset(serial_state_t *serial);
void serial_set_irq_sink(serial_state_t *serial, rigel_serial_irq_sink_t sink);
void serial_write_serdat(serial_state_t *serial, rigel_u16 value);
void serial_write_serper(serial_state_t *serial, rigel_u16 value);
rigel_u16 serial_read_serdatr(const serial_state_t *serial);
/* Colour clocks to the end of a word in either direction; 0xffffffff when idle. */
rigel_u32 serial_cycles_to_next_event(const serial_state_t *serial);
rigel_u32 serial_read_tx(serial_state_t *serial, rigel_serial_word_t *out, rigel_u32 max);
rigel_u32 serial_write_rx(serial_state_t *serial, const rigel_u16 *words, rigel_u32 count);
void serial_step(serial_state_t *serial, rigel_u32 cycles);
void serial_receive_byte(serial_state_t *serial, rigel_u8 byte);
void serial_clear_rbf(serial_state_t *serial);
bool serial_tx_available(const serial_state_t *serial);
bool serial_pop_tx_byte(serial_state_t *serial, rigel_u8 *byte_out);
void serial_set_tx_instant(serial_state_t *serial, bool enabled);

#endif
