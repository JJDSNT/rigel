#include "rigel/rigel_serial.h"

#include "core/rigel_context.h"
#include "chipset/paula/serial.h"

void rigel_serial_receive_byte(RigelContext *ctx, rigel_u8 byte)
{
    if (ctx == NULL) {
        return;
    }

    serial_receive_byte(&ctx->chipset.paula.serial, byte);
}

bool rigel_serial_tx_available(const RigelContext *ctx)
{
    if (ctx == NULL) {
        return false;
    }

    return serial_tx_available(&ctx->chipset.paula.serial);
}

bool rigel_serial_pop_tx_byte(RigelContext *ctx, rigel_u8 *byte_out)
{
    if (ctx == NULL || byte_out == NULL) {
        return false;
    }

    return serial_pop_tx_byte(&ctx->chipset.paula.serial, byte_out);
}

rigel_u32 rigel_serial_read_tx(RigelContext *ctx, rigel_serial_word_t *out, rigel_u32 max_words)
{
    if (ctx == NULL || out == NULL) {
        return 0;
    }

    return serial_read_tx(&ctx->chipset.paula.serial, out, max_words);
}

rigel_u32 rigel_serial_tx_lost(const RigelContext *ctx)
{
    return ctx != NULL ? ctx->chipset.paula.serial.tx_lost : 0u;
}

rigel_u32 rigel_serial_write_rx(RigelContext *ctx, const rigel_u16 *words, rigel_u32 count)
{
    if (ctx == NULL || words == NULL) {
        return 0;
    }

    return serial_write_rx(&ctx->chipset.paula.serial, words, count);
}

void rigel_serial_set_tx_instant(RigelContext *ctx, bool enabled)
{
    if (ctx == NULL) {
        return;
    }

    serial_set_tx_instant(&ctx->chipset.paula.serial, enabled);
}
