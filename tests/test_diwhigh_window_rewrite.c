/*
 * DIWHIGH holds from its own write to the next write of DIWSTRT or DIWSTOP.
 *
 * Rigel reads the display window twice: once for the geometry of the frame
 * that rigel_denise_get_video_desc() reports, once line by line for the
 * picture. Both must take the high bits from DIWHIGH for the same writes,
 * and both must go back to the bits of the original chips when DIWSTRT or
 * DIWSTOP is written after it.
 */
#include "core/rigel_context.h"
#include "denise/video/display_window.h"
#include "rigel/rigel.h"

#include <stdio.h>

static int failed;

static void expect(RigelContext *ctx, const char *name,
                   unsigned x_start, unsigned x_stop,
                   unsigned y_start, unsigned y_stop,
                   unsigned line_hstart, unsigned line_vstop)
{
    rigel_denise_video_desc_t video;
    rigel_denise_window_t window = rigel_denise_display_window_now(&ctx->chipset.denise);

    if (!rigel_denise_get_video_desc(ctx, &video)) {
        printf("FAIL %s: no video description\n", name);
        failed = 1;
        return;
    }
    if (video.visible_x_start != x_start || video.visible_x_stop != x_stop ||
        video.visible_y_start != y_start || video.visible_y_stop != y_stop ||
        window.hstart != line_hstart || window.vstop != line_vstop) {
        printf("FAIL %s: frame x %u..%u y %u..%u (expected x %u..%u y %u..%u), "
               "line by line hstart %u vstop %u (expected %u, %u)\n",
               name,
               (unsigned)video.visible_x_start, (unsigned)video.visible_x_stop,
               (unsigned)video.visible_y_start, (unsigned)video.visible_y_stop,
               x_start, x_stop, y_start, y_stop,
               (unsigned)window.hstart, (unsigned)window.vstop,
               line_hstart, line_vstop);
        failed = 1;
        return;
    }
    printf("PASS %s\n", name);
}

static RigelContext *machine(rigel_chipset_model_t model)
{
    rigel_config_t cfg = { 0 };
    RigelContext *ctx;

    cfg.chipset_model = model;
    cfg.video_std = RIGEL_VIDEO_PAL;
    ctx = rigel_create(&cfg);
    if (ctx != NULL)
        rigel_custom_write16(ctx, RIGEL_REG_BPLCON0, 0x1200u);  /* one lores plane */
    return ctx;
}

int main(void)
{
    RigelContext *ctx = machine(RIGEL_CHIPSET_ECS);

    if (ctx == NULL)
        return 1;

    /* The ninth bit of the horizontal start, then DIWSTRT again. */
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTRT, 0x2c81u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTOP, 0xf4c1u);
    expect(ctx, "no DIWHIGH yet", 129u, 449u, 44u, 244u, 129u, 244u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWHIGH, 0x0020u);
    expect(ctx, "DIWHIGH moves the start to 385", 385u, 449u, 44u, 244u, 385u, 244u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTRT, 0x2c81u);
    expect(ctx, "DIWSTRT written after it", 129u, 449u, 44u, 244u, 129u, 244u);

    /* The ninth bit of the last line, then DIWSTOP again. */
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTOP, 0x2cc1u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWHIGH, 0x2100u);
    expect(ctx, "DIWHIGH gives line 300", 129u, 449u, 44u, 300u, 129u, 300u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTOP, 0xf4c1u);
    expect(ctx, "DIWSTOP written after it", 129u, 449u, 44u, 244u, 129u, 244u);

    /* Written again, it holds again. */
    rigel_custom_write16(ctx, RIGEL_REG_DIWHIGH, 0x2000u);
    expect(ctx, "DIWHIGH written again", 129u, 449u, 44u, 244u, 129u, 244u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWHIGH, 0x2020u);
    expect(ctx, "and with another value", 385u, 449u, 44u, 244u, 385u, 244u);

    /* A DIWHIGH of zero is a value like any other: the window stops at 193. */
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTRT, 0x2c81u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTOP, 0xf4c1u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWHIGH, 0x0000u);
    expect(ctx, "DIWHIGH written as zero", 129u, 193u, 44u, 244u, 129u, 244u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTOP, 0xf4c1u);
    expect(ctx, "DIWSTOP after the zero", 129u, 449u, 44u, 244u, 129u, 244u);
    rigel_destroy(ctx);

    /* The original chips have no DIWHIGH. */
    ctx = machine(RIGEL_CHIPSET_OCS);
    if (ctx == NULL)
        return 1;
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTRT, 0x2c81u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTOP, 0xf4c1u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWHIGH, 0x0020u);
    expect(ctx, "OCS ignores DIWHIGH", 129u, 449u, 44u, 244u, 129u, 244u);
    rigel_destroy(ctx);

    return failed;
}
