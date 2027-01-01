/* The fetch of a line begins when the beam comes to DDFSTRT. A program that
 * writes DDFSTRT and DDFSTOP later than that, for the lines below, leaves the
 * fetch of the current line where it began; a start the beam has already passed
 * gives that line no fetch at all. Only bitplane DMA reads Chip RAM here. */
#include "rigel/rigel.h"

#include <stdio.h>

enum {
    BPL1MOD = 0x108,
    COLOR00 = 0x180,
    COLOR01 = 0x182,
    FIRST_LINE = 0x40,
    FIRST_COLUMN = 96,      /* of the raster frame, which starts at line 26 */
    FIRST_ROW = 26
};

struct reads {
    unsigned count;
    rigel_u32 first, last;
};

static rigel_u16 ram_read16(void *opaque, rigel_u32 addr)
{
    struct reads *reads = opaque;

    if (reads->count++ == 0u)
        reads->first = addr;
    reads->last = addr;
    return 0xffffu;
}

static void run_to(RigelContext *ctx, unsigned line, unsigned hpos)
{
    for (;;) {
        rigel_beam_geometry_t beam = rigel_get_beam_geometry(ctx);

        if (beam.vpos == line && beam.hpos == hpos)
            return;
        rigel_step(ctx, 1);
    }
}

/* DDFSTRT $38 and DDFSTOP $D0 until hpos on the first line, then $20 and $D8. */
static int run(const char *name, unsigned hpos, unsigned words, unsigned first_column)
{
    struct reads reads = { 0 };
    rigel_config_t cfg = { 0 };
    RigelContext *ctx;
    rigel_u32 expected = 0u;
    unsigned line;
    int failed = 0;

    cfg.video_std = RIGEL_VIDEO_PAL;
    cfg.chip_ram.opaque = &reads;
    cfg.chip_ram.read16 = ram_read16;
    ctx = rigel_create(&cfg);
    if (ctx == NULL)
        return 1;

    rigel_custom_write16(ctx, RIGEL_REG_DIWSTRT, 0x2c40u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTOP, 0x2cc1u);
    rigel_custom_write16(ctx, RIGEL_REG_DDFSTRT, 0x0038u);
    rigel_custom_write16(ctx, RIGEL_REG_DDFSTOP, 0x00d0u);
    rigel_custom_write16(ctx, BPL1MOD, 0u);
    rigel_custom_write16(ctx, RIGEL_REG_BPL1PTH, 0u);
    rigel_custom_write16(ctx, RIGEL_REG_BPL1PTL, 0u);
    rigel_custom_write16(ctx, COLOR00, 0x0000u);
    rigel_custom_write16(ctx, COLOR01, 0x0fffu);
    rigel_custom_write16(ctx, RIGEL_REG_DMACON,
                         RIGEL_SETCLR | RIGEL_DMACON_DMAEN | RIGEL_DMACON_BPLEN);

    run_to(ctx, FIRST_LINE, 4u);
    rigel_custom_write16(ctx, RIGEL_REG_BPLCON0, 0x1200u);
    for (line = FIRST_LINE; line < FIRST_LINE + 4u; ++line) {
        unsigned count = line == FIRST_LINE ? words : 24u;

        if (line == FIRST_LINE) {
            run_to(ctx, line, hpos);
            rigel_custom_write16(ctx, RIGEL_REG_DDFSTRT, 0x0020u);
            rigel_custom_write16(ctx, RIGEL_REG_DDFSTOP, 0x00d8u);
        }
        run_to(ctx, line + 1u, 0u);
        if (reads.count != count ||
            (count != 0u && (reads.first != expected ||
                             reads.last != expected + (count - 1u) * 2u))) {
            printf("FAIL %s: line %u reads %u words from %u to %u, expected %u from %u\n",
                   name, line, reads.count, (unsigned)reads.first, (unsigned)reads.last,
                   count, (unsigned)expected);
            failed = 1;
        }
        expected += count * 2u;
        reads.count = 0u;
    }

#if !defined(RIGEL_ENABLE_RASTER_FRAME) || RIGEL_ENABLE_RASTER_FRAME
    {
        rigel_frame_t frame;
        const rigel_u32 *row;
        unsigned column = FIRST_COLUMN;

        run_to(ctx, 4u, 0u);
        if (!rigel_get_raster_frame(ctx, &frame) || frame.pixels == NULL) {
            printf("FAIL %s: no raster frame\n", name);
            rigel_destroy(ctx);
            return 1;
        }
        row = (const rigel_u32 *)frame.pixels + (FIRST_LINE - FIRST_ROW) * frame.width;
        while (column < 480u && (row[(column - FIRST_COLUMN) * 2u] & 0xffffffu) == 0u)
            ++column;
        if (column != first_column) {
            printf("FAIL %s: the picture of the line begins at column %u, expected %u\n",
                   name, column, first_column);
            failed = 1;
        }
    }
#else
    (void)first_column;
#endif

    rigel_destroy(ctx);
    if (!failed)
        printf("PASS %s\n", name);
    return failed;
}

int main(void)
{
    /* Word 0 is shown 17 low resolution pixels after DDFSTRT. */
    int failed = run("before both starts", 0x10u, 24u, FIRST_COLUMN);

    failed |= run("after the fetch has begun", 0x3bu, 21u, 0x38u * 2u + 17u);
    failed |= run("between the new start and the old one", 0x30u, 0u, 480u);
    return failed;
}
