/*
 * A sprite is sixteen low resolution pixels wide wherever it is shown.
 *
 * Sprite 0 starts at low resolution position 160 on lines 100 to 109. The
 * frame of the whole raster has two columns for each low resolution pixel
 * and starts at position 96, so the sprite is columns 128 to 159 there,
 * whatever the playfield of that line is: low resolution, high resolution,
 * or no planes at all in a frame that was high resolution further up.
 *
 * The last one is the case that went wrong: the line was drawn in the pixels
 * of the high resolution frame and stored as if it were low resolution.
 */
#include "agnus/mmio/agnus_regs.h"
#include "core/rigel_context.h"
#include "rigel/rigel.h"

#include <stdio.h>

#define BPLCON0 0x100u
#define DIWSTRT 0x08eu
#define DIWSTOP 0x090u
#define COLOR00 0x180u
#define COLOR17 0x1a2u
#define SPR0POS 0x140u
#define SPR0CTL 0x142u
#define SPR0DATA 0x144u
#define SPR0DATB 0x146u

#define LINE 105u
#define RED(p)  (((p) & 0x00ffffffu) != 0u && ((p) & 0x00ffffffu) != blue)

static rigel_u16 ram_read16(void *opaque, rigel_u32 addr)
{
    (void)opaque;
    (void)addr;
    return 0u;      /* planes of colour 0: nothing in front of the sprite */
}

static void ram_write16(void *opaque, rigel_u32 addr, rigel_u16 value)
{
    (void)opaque;
    (void)addr;
    (void)value;
}

static void run_to(RigelContext *ctx, unsigned line, unsigned column)
{
    for (;;) {
        rigel_beam_geometry_t beam = rigel_get_beam_geometry(ctx);

        if (beam.vpos == line && beam.hpos >= column)
            return;
        rigel_step(ctx, 1);
    }
}

/* First and last column of the row that are not the border colour, or -1. */
static void span(const rigel_u32 *row, unsigned count, rigel_u32 blue, int *first, int *last)
{
    unsigned x;

    *first = -1;
    *last = -1;
    for (x = 0; x < count; ++x) {
        if (RED(row[x])) {
            if (*first < 0)
                *first = (int)x;
            *last = (int)x;
        }
    }
}

/*
 * top:    BPLCON0 for the upper part of every frame, from line 30.
 * then1, then2: written at the start of line 50, or 0 for nothing.
 * stored_first, stored_last: where the sprite is in the line as the frame
 * keeps it, in that frame's own pixels.
 */
static int one(const char *name, rigel_u16 top, rigel_u16 then1, rigel_u16 then2,
               int stored_first, int stored_last)
{
    rigel_config_t cfg = { 0 };
    RigelContext *ctx;
    rigel_frame_t frame;
    const rigel_u32 *pixels;
    const rigel_u32 *stored;
    rigel_u32 blue;
    int first, last, sfirst, slast;
    unsigned n;
    int failed = 0;

    cfg.chip_ram.read16 = ram_read16;
    cfg.chip_ram.write16 = ram_write16;
    cfg.video_std = RIGEL_VIDEO_PAL;
    ctx = rigel_create(&cfg);
    if (ctx == NULL)
        return 1;

    rigel_custom_write16(ctx, BPLCON0, top);
    rigel_custom_write16(ctx, DIWSTRT, 0x2c81u);
    rigel_custom_write16(ctx, DIWSTOP, 0xf4c1u);
    rigel_custom_write16(ctx, AGNUS_DDFSTRT, 0x0038u);
    rigel_custom_write16(ctx, AGNUS_DDFSTOP, 0x00d0u);
    rigel_custom_write16(ctx, COLOR00, 0x000fu);
    rigel_custom_write16(ctx, COLOR17, 0x0f00u);
    rigel_custom_write16(ctx, AGNUS_DMACON, 0x8000u | 0x0200u | 0x0100u);

    for (n = 0; n < 3u; ++n) {
        run_to(ctx, 311u, 0u);
        run_to(ctx, 30u, 0u);
        rigel_custom_write16(ctx, BPLCON0, top);
        /* No sprite DMA: these values are the sprite, written every frame. */
        rigel_custom_write16(ctx, SPR0POS, 0x6450u);
        rigel_custom_write16(ctx, SPR0CTL, 0x6e00u);
        rigel_custom_write16(ctx, SPR0DATB, 0x0000u);
        rigel_custom_write16(ctx, SPR0DATA, 0xffffu);
        run_to(ctx, 50u, 0u);
        if (then1 != 0u)
            rigel_custom_write16(ctx, BPLCON0, then1);
        if (then2 != 0u)
            rigel_custom_write16(ctx, BPLCON0, then2);
    }
    run_to(ctx, 311u, 0u);
    run_to(ctx, 20u, 0u);

    if (!rigel_get_raster_frame(ctx, &frame) || frame.pixels == NULL ||
        frame.width != 768u) {
        printf("FAIL %s: no raster frame\n", name);
        rigel_destroy(ctx);
        return 1;
    }
    pixels = (const rigel_u32 *)frame.pixels;
    blue = pixels[(LINE - 26u) * frame.width + 4u] & 0x00ffffffu;
    span(&pixels[(LINE - 26u) * frame.width], frame.width, blue, &first, &last);
    if (first != 128 || last != 159) {
        printf("FAIL %s: the sprite is columns %d to %d of the raster, expected 128 to 159\n",
               name, first, last);
        failed = 1;
    }

    /* The line as the frame keeps it does not change with this. */
    stored = ctx->chipset.denise.output.frame_rgba[ctx->chipset.denise.output.front_idx][LINE];
    span(stored, RIGEL_DENISE_MAX_SCANLINE_PIXELS, blue, &sfirst, &slast);
    if (sfirst != stored_first || slast != stored_last) {
        printf("FAIL %s: the frame keeps the sprite in %d to %d, expected %d to %d\n",
               name, sfirst, slast, stored_first, stored_last);
        failed = 1;
    }

    if (!failed)
        printf("PASS %s\n", name);
    rigel_destroy(ctx);
    return failed;
}

int main(void)
{
    int failed = 0;

#if defined(RIGEL_ENABLE_RASTER_FRAME) && !RIGEL_ENABLE_RASTER_FRAME
    printf("PASS no raster frame in this build\n");
    return 0;
#endif

    failed |= one("low resolution, one plane", 0x1200u, 0u, 0u, 160, 175);
    failed |= one("low resolution, no planes", 0x0200u, 0u, 0u, 160, 175);
    failed |= one("high resolution, one plane", 0x9200u, 0u, 0u, 320, 351);
    failed |= one("no planes after high resolution", 0x1200u, 0xc200u, 0x0200u, 320, 351);

    return failed;
}
