#include "paula/serial.h"

#include <stddef.h>

static rigel_u32 serial_cycles_per_bit(const serial_state_t *serial)
{
    rigel_u32 value = (rigel_u32)(serial->serper & 0x7fffu) + 1u;
    return value != 0 ? value : 1u;
}

/* The transmitter shifts until the last 1 has left, so the word itself says how
 * long it is: usually eight data bits and a stop bit. A start bit comes first. */
static rigel_u8 serial_bits(rigel_u16 word)
{
    rigel_u8 bits = 1u;

    while (word != 0u) {
        bits++;
        word >>= 1;
    }
    return bits;
}

static rigel_u32 serial_rx_cycles(const serial_state_t *serial)
{
    return ((serial->serper & 0x8000u) != 0u ? 11u : 10u) * serial_cycles_per_bit(serial);
}

static void serial_raise_irq(serial_state_t *serial, rigel_u16 mask)
{
    if (serial != NULL && serial->irq.raise != NULL) {
        serial->irq.raise(serial->irq.opaque, mask);
    }
}

static void serial_queue_tx(serial_state_t *serial, rigel_u16 word)
{
    rigel_serial_word_t *sent;

    if (serial->tx_written - serial->tx_read >= RIGEL_PAULA_SERIAL_TX_SIZE) {
        serial->tx_lost++;
        return;
    }

    sent = &serial->tx[serial->tx_written++ % RIGEL_PAULA_SERIAL_TX_SIZE];
    sent->time = serial->time;
    sent->word = word;
    sent->bits = serial_bits(word);
}

static void serial_start_tx_shift(serial_state_t *serial)
{
    if (serial == NULL || !serial->tx_buffer_valid || serial->tx_shift_busy) {
        return;
    }

    serial->tx_shift_reg = serial->tx_buffer;
    serial->tx_shift_busy = true;
    serial->tx_cycles_remaining = serial_bits(serial->tx_shift_reg) * serial_cycles_per_bit(serial);
    serial->tx_buffer_valid = false;

    if (serial->tx_instant) {
        serial_queue_tx(serial, serial->tx_shift_reg);
    }

    serial_raise_irq(serial, RIGEL_PAULA_SERIAL_INTREQ_TBE);
}

void serial_reset(serial_state_t *serial)
{
    rigel_serial_irq_sink_t irq;

    if (serial == NULL) {
        return;
    }

    irq = serial->irq;

    serial->serper = 0;
    serial->tx_buffer = 0;
    serial->tx_buffer_valid = false;
    serial->tx_shift_reg = 0;
    serial->tx_shift_busy = false;
    serial->tx_cycles_remaining = 0;
    serial->rx_buffer = 0;
    serial->rx_buffer_full = false;
    serial->overrun = false;
    serial->rxd_level = true;
    serial->tx_instant = false;
    serial->time = 0;
    serial->tx_written = serial->tx_read = serial->tx_lost = 0;
    serial->rx_written = serial->rx_read = 0;
    serial->rx_cycles_remaining = 0;
    serial->irq = irq;
}

void serial_set_irq_sink(serial_state_t *serial, rigel_serial_irq_sink_t sink)
{
    if (serial == NULL) {
        return;
    }

    serial->irq = sink;
}

void serial_write_serdat(serial_state_t *serial, rigel_u16 value)
{
    if (serial == NULL) {
        return;
    }

    if (serial->tx_instant) {
        serial_queue_tx(serial, value);
        serial_raise_irq(serial, RIGEL_PAULA_SERIAL_INTREQ_TBE);
        return;
    }

    serial->tx_buffer = value;
    serial->tx_buffer_valid = true;

    if (!serial->tx_shift_busy) {
        serial_start_tx_shift(serial);
    }
}

void serial_write_serper(serial_state_t *serial, rigel_u16 value)
{
    if (serial == NULL) {
        return;
    }

    serial->serper = value;
}

rigel_u16 serial_read_serdatr(const serial_state_t *serial)
{
    rigel_u16 value;

    if (serial == NULL) {
        return 0xffffu;
    }

    value = (rigel_u16)(serial->rx_buffer & 0x03ffu);

    if (serial->overrun) {
        value |= 0x8000u;
    }
    if (serial->rx_buffer_full) {
        value |= 0x4000u;
    }
    if (!serial->tx_buffer_valid) {
        value |= 0x2000u;
    }
    if (!serial->tx_shift_busy) {
        value |= 0x1000u;
    }
    if (serial->rxd_level) {
        value |= 0x0800u;
    }

    return value;
}

static void serial_step_tx(serial_state_t *serial, rigel_u32 cycles)
{
    if (!serial->tx_shift_busy) {
        serial_start_tx_shift(serial);
    }

    while (serial->tx_shift_busy) {
        rigel_u16 sent = serial->tx_shift_reg;

        if (cycles < serial->tx_cycles_remaining) {
            serial->tx_cycles_remaining -= cycles;
            return;
        }

        /* The next word starts where this one ended, not where the step ends. */
        cycles -= serial->tx_cycles_remaining;
        serial->tx_cycles_remaining = 0;
        serial->tx_shift_busy = false;
        serial->tx_shift_reg = 0;

        if (!serial->tx_instant) {
            rigel_u64 end = serial->time;
            serial->time = end - cycles;
            serial_queue_tx(serial, sent);
            serial->time = end;
        }

        serial_start_tx_shift(serial);
    }
}

static void serial_receive_word(serial_state_t *serial, rigel_u16 word)
{
    if (serial->rx_buffer_full) {
        serial->overrun = true;
    }

    serial->rx_buffer = word;
    serial->rx_buffer_full = true;
    serial->rxd_level = true;

    serial_raise_irq(serial, RIGEL_PAULA_SERIAL_INTREQ_RBF);
}

static void serial_step_rx(serial_state_t *serial, rigel_u32 cycles)
{
    while (serial->rx_read != serial->rx_written) {
        bool nine = (serial->serper & 0x8000u) != 0u;

        if (serial->rx_cycles_remaining == 0u) {
            serial->rx_cycles_remaining = serial_rx_cycles(serial);
        }
        if (cycles < serial->rx_cycles_remaining) {
            serial->rx_cycles_remaining -= cycles;
            return;
        }

        cycles -= serial->rx_cycles_remaining;
        serial->rx_cycles_remaining = 0;
        /* The stop bit follows the data. */
        serial_receive_word(serial, (rigel_u16)(nine ?
            (serial->rx[serial->rx_read % RIGEL_PAULA_SERIAL_RX_SIZE] & 0x01ffu) | 0x0200u :
            (serial->rx[serial->rx_read % RIGEL_PAULA_SERIAL_RX_SIZE] & 0x00ffu) | 0x0100u));
        serial->rx_read++;
    }
}

void serial_step(serial_state_t *serial, rigel_u32 cycles)
{
    if (serial == NULL) {
        return;
    }

    serial->time += cycles;
    serial_step_tx(serial, cycles);
    serial_step_rx(serial, cycles);
}

rigel_u32 serial_cycles_to_next_event(const serial_state_t *serial)
{
    rigel_u32 next = 0xffffffffu;

    if (serial->tx_shift_busy) {
        next = serial->tx_cycles_remaining;
    }
    if (serial->rx_read != serial->rx_written) {
        rigel_u32 rx = serial->rx_cycles_remaining != 0u ?
            serial->rx_cycles_remaining : serial_rx_cycles(serial);
        if (rx < next) {
            next = rx;
        }
    }
    return next;
}

void serial_receive_byte(serial_state_t *serial, rigel_u8 byte)
{
    if (serial != NULL) {
        serial_receive_word(serial, (rigel_u16)byte | 0x0100u);
    }
}

rigel_u32 serial_write_rx(serial_state_t *serial, const rigel_u16 *words, rigel_u32 count)
{
    rigel_u32 done = 0;

    while (done < count && serial->rx_written - serial->rx_read < RIGEL_PAULA_SERIAL_RX_SIZE) {
        serial->rx[serial->rx_written++ % RIGEL_PAULA_SERIAL_RX_SIZE] = words[done++];
    }
    return done;
}

/* The data stays readable; only the flags go. */
void serial_clear_rbf(serial_state_t *serial)
{
    if (serial == NULL) {
        return;
    }

    serial->rx_buffer_full = false;
    serial->overrun = false;
}

bool serial_tx_available(const serial_state_t *serial)
{
    return serial != NULL && serial->tx_read != serial->tx_written;
}

rigel_u32 serial_read_tx(serial_state_t *serial, rigel_serial_word_t *out, rigel_u32 max)
{
    rigel_u32 done = 0;

    while (done < max && serial->tx_read != serial->tx_written) {
        out[done++] = serial->tx[serial->tx_read++ % RIGEL_PAULA_SERIAL_TX_SIZE];
    }
    return done;
}

bool serial_pop_tx_byte(serial_state_t *serial, rigel_u8 *byte_out)
{
    rigel_serial_word_t sent;

    if (serial == NULL || byte_out == NULL || serial_read_tx(serial, &sent, 1u) == 0u) {
        return false;
    }

    *byte_out = (rigel_u8)sent.word;
    return true;
}

void serial_set_tx_instant(serial_state_t *serial, bool enabled)
{
    if (serial == NULL) {
        return;
    }

    serial->tx_instant = enabled;
}
