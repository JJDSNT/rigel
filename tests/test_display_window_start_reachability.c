/* A normal PAL line counts horizontal DIW positions from 2. A start of 0 or
 * 1 must not latch the window open when its stop is also unreachable. After
 * restoring a reachable start, the first line still has its left border.
 *
 * Check rendered pixels rather than the implementation's window flags. The
 * current-scanline inspection API also works without the optional raster.
 * This focused test does not qualify every line of the carried-window model.
 */
#include "rigel/rigel.h"

#include <stdio.h>

#define COLOR00 0x180u
#define COLOR01 0x182u
#define BORDER  0x00000088u
#define INSIDE  0x00ffffffu

static rigel_u16 ram_read16(void *opaque, rigel_u32 address)
{
    (void)opaque;
    (void)address;
    return 0xffffu;
}

static void ram_write16(void *opaque, rigel_u32 address, rigel_u16 value)
{
    (void)opaque;
    (void)address;
    (void)value;
}

static void quiet_log(const char *message, void *opaque)
{
    (void)message;
    (void)opaque;
}

static void quiet_event(const rigel_log_event_t *event, void *opaque)
{
    (void)event;
    (void)opaque;
}

static int run_to_line(RigelContext *ctx, unsigned line)
{
    unsigned budget;

    for (budget = 0; budget < 1000000u; ++budget) {
        rigel_beam_geometry_t beam = rigel_get_beam_geometry(ctx);

        if (beam.vpos == line && beam.hpos == 0u)
            return 0;
        rigel_step(ctx, 1u);
    }
    printf("FAIL timeout reaching line %u\n", line);
    return 1;
}

static int pixel(const rigel_denise_scanline_t *scanline, const char *name,
                 unsigned line, unsigned column, unsigned scale, rigel_u32 expected)
{
    unsigned index = column * scale;

    if (scanline->pixels_rgba == NULL || index >= scanline->width) {
        printf("FAIL %s: no pixel for line %u column $%03x\n", name, line, column);
        return 1;
    }
    if (scanline->pixels_rgba[index] != expected) {
        printf("FAIL %s: line %u column $%03x is %08x, expected %08x\n",
               name, line, column, (unsigned)scanline->pixels_rgba[index],
               (unsigned)expected);
        return 1;
    }
    return 0;
}

static int check_line(RigelContext *ctx, const char *name, unsigned line, unsigned scale)
{
    rigel_denise_scanline_t scanline;
    int failed = 0;

    if (run_to_line(ctx, line + 1u))
        return 1;
    /* At the transition the inspection buffer holds the line just composed. */
    if (!rigel_denise_get_current_scanline(ctx, &scanline)) {
        printf("FAIL %s: no composed scanline\n", name);
        return 1;
    }
    failed |= pixel(&scanline, name, line, 0x090u, scale, BORDER);
    failed |= pixel(&scanline, name, line, 0x0c7u, scale, BORDER);
    failed |= pixel(&scanline, name, line, 0x0c8u, scale, INSIDE);
    failed |= pixel(&scanline, name, line, 0x0d0u, scale, INSIDE);
    return failed;
}

static int run_case(unsigned start, int hires, int restore_stop)
{
    rigel_config_t cfg = { 0 };
    RigelContext *ctx;
    char name[96];
    unsigned scale = hires ? 2u : 1u;
    int failed = 0;

    (void)snprintf(name, sizeof(name), "%s HSTART=$%03x, restored stop $%03x",
                   hires ? "hires" : "lores", start, restore_stop ? 0x1c1u : 0x1efu);
    cfg.video_std = RIGEL_VIDEO_PAL;
    cfg.cycle_exact = true;
    cfg.chip_ram.read16 = ram_read16;
    cfg.chip_ram.write16 = ram_write16;
    cfg.log_fn = quiet_log;
    cfg.log_event_fn = quiet_event;
    ctx = rigel_create(&cfg);
    if (ctx == NULL) {
        printf("FAIL %s: cannot create context\n", name);
        return 1;
    }

    rigel_custom_write16(ctx, RIGEL_REG_DIWSTRT, 0x2cc8u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTOP, 0xf4c1u);
    rigel_custom_write16(ctx, RIGEL_REG_BPLCON0, hires ? 0x9200u : 0x1200u);
    rigel_custom_write16(ctx, RIGEL_REG_DDFSTRT, hires ? 0x003cu : 0x0030u);
    rigel_custom_write16(ctx, RIGEL_REG_DDFSTOP, hires ? 0x00d4u : 0x00d0u);
    rigel_custom_write16(ctx, COLOR00, 0x0008u);
    rigel_custom_write16(ctx, COLOR01, 0x0fffu);
    rigel_custom_write16(ctx, RIGEL_REG_DMACON,
                         RIGEL_SETCLR | RIGEL_DMACON_DMAEN | RIGEL_DMACON_BPLEN);

    /* Establish a normal window first, so any carried state is cleared. */
    failed |= check_line(ctx, name, 50u, scale);
    if (run_to_line(ctx, 60u)) {
        failed = 1;
        goto done;
    }
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTRT, (rigel_u16)(0x2c00u | start));
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTOP, 0xf4efu);
    if (run_to_line(ctx, 90u)) {
        failed = 1;
        goto done;
    }
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTRT, 0x2cc8u);
    if (restore_stop)
        rigel_custom_write16(ctx, RIGEL_REG_DIWSTOP, 0xf4c1u);
    failed |= check_line(ctx, name, 90u, scale);

    /* A reachable stop closes this line and the following one begins closed.
     * Without that stop, subsequent-line carry is tested by the wider DIW
     * suite; it is outside this first-restored-line regression assertion. */
    if (restore_stop)
        failed |= check_line(ctx, name, 91u, scale);

done:
    rigel_destroy(ctx);
    if (!failed)
        printf("PASS %s\n", name);
    return failed;
}

int main(void)
{
    unsigned start;
    int hires, restore_stop;
    int failed = 0;

    for (hires = 0; hires < 2; ++hires)
        for (start = 0; start <= 1u; ++start)
            for (restore_stop = 0; restore_stop < 2; ++restore_stop)
                failed |= run_case(start, hires, restore_stop);
    return failed;
}
