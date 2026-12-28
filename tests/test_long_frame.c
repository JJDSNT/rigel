/*
 * The long frame bit without interlace.
 *
 * LOF, bit 15 of VPOSR, says that the frame has one line more: 313 lines
 * instead of 312 in PAL. Interlace flips it at every frame. Without
 * interlace nothing flips it and nothing clears it: it keeps the value it
 * has, and a write to VPOSW gives it one. A PAL machine showing its usual
 * picture without interlace runs with the bit set, at 313 lines a frame,
 * and programs wait for line 312 there: with the bit cleared behind their
 * back that line never comes.
 *
 * Each check below measures whole frames: the highest line the beam
 * reaches and the clocks from one line 0 to the next.
 */
#include "rigel/rigel.h"

#include <stdio.h>

#define LINE_CLOCKS 227u
#define SHORT_FRAME 312u
#define LONG_FRAME  313u

#define VPOSR   0x004u
#define VPOSW   0x02au
#define INTREQR 0x01eu
#define INTREQ  0x09cu
#define BPLCON0 0x100u
#define VERTB   0x0020u

static int failures;

static void check(const char *what, int ok)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        failures++;
    }
}

static void run_to_frame_start(RigelContext *ctx)
{
    while (rigel_get_beam_geometry(ctx).vpos == 0u)
        rigel_step(ctx, 1);
    while (rigel_get_beam_geometry(ctx).vpos != 0u)
        rigel_step(ctx, 1);
}

/* Lines of the frame that starts now. Leaves the beam at the start of the next. */
static unsigned frame_lines(RigelContext *ctx, rigel_u32 *clocks)
{
    unsigned last = 0;
    rigel_u32 n = 0;

    for (;;) {
        rigel_u16 vpos;

        rigel_step(ctx, 1);
        n++;
        vpos = rigel_get_beam_geometry(ctx).vpos;
        if (vpos == 0u && last != 0u)
            break;
        last = vpos;
    }
    if (clocks != NULL)
        *clocks = n;
    return last + 1u;
}

static int long_bit(RigelContext *ctx)
{
    return (rigel_custom_read16(ctx, VPOSR) & 0x8000u) != 0u;
}

static void frames_are(RigelContext *ctx, const char *what, unsigned lines)
{
    char text[160];
    unsigned i;

    for (i = 0; i < 3u; ++i) {
        rigel_u32 clocks = 0;
        unsigned got = frame_lines(ctx, &clocks);

        snprintf(text, sizeof(text), "%s: frame %u has %u lines and %lu clocks, expected %u and %lu",
                 what, i, got, (unsigned long)clocks, lines, (unsigned long)lines * LINE_CLOCKS);
        check(text, got == lines && clocks == lines * LINE_CLOCKS);
    }
    snprintf(text, sizeof(text), "%s: the bit in VPOSR", what);
    check(text, long_bit(ctx) == (lines == LONG_FRAME));
    snprintf(text, sizeof(text), "%s: the frame length the host is told", what);
    check(text, rigel_get_frame_cycles(ctx) == lines * LINE_CLOCKS);
}

/* Clocks from one vertical blank request to the next. */
static rigel_u32 vertb_period(RigelContext *ctx)
{
    rigel_u32 n = 0;

    rigel_custom_write16(ctx, INTREQ, VERTB);
    while ((rigel_custom_read16(ctx, INTREQR) & VERTB) == 0u)
        rigel_step(ctx, 1);
    rigel_custom_write16(ctx, INTREQ, VERTB);
    while ((rigel_custom_read16(ctx, INTREQR) & VERTB) == 0u) {
        rigel_step(ctx, 1);
        n++;
    }
    return n;
}

/* CIA-B counts the lines in its time of day. */
static rigel_u32 line_counter(RigelContext *ctx)
{
    rigel_u32 hi = rigel_cia_read(ctx, 1, 0xa);
    rigel_u32 mid = rigel_cia_read(ctx, 1, 0x9);
    rigel_u32 lo = rigel_cia_read(ctx, 1, 0x8);

    return (hi << 16) | (mid << 8) | lo;
}

static void positions_follow(RigelContext *ctx)
{
    static const rigel_u32 later[] = {
        1u, LINE_CLOCKS, LONG_FRAME * LINE_CLOCKS - 1u, LONG_FRAME * LINE_CLOCKS,
        2u * LONG_FRAME * LINE_CLOCKS + 5000u
    };
    rigel_beam_geometry_t from;
    rigel_u32 done = 0;
    unsigned i;

    /* from the middle of the last line of a long frame */
    for (done = 0; done < 2u * LONG_FRAME * LINE_CLOCKS; ++done) {
        if (rigel_get_beam_geometry(ctx).vpos == LONG_FRAME - 1u)
            break;
        rigel_step(ctx, 1);
    }
    if (rigel_get_beam_geometry(ctx).vpos != LONG_FRAME - 1u) {
        check("the beam reaches line 312 of a long frame", 0);
        return;
    }
    done = 0;
    rigel_step(ctx, 100);
    from = rigel_get_beam_geometry(ctx);
    for (i = 0; i < sizeof(later) / sizeof(later[0]); ++i) {
        rigel_beam_geometry_t now;
        rigel_u16 vpos = 0xffffu, hpos = 0xffffu;
        char text[160];
        bool known;

        while (done < later[i]) {
            rigel_step(ctx, 1);
            done++;
        }
        now = rigel_get_beam_geometry(ctx);
        known = rigel_beam_position_at(&from, from.time + later[i], &vpos, &hpos);
        snprintf(text, sizeof(text),
                 "the position %lu clocks after a snapshot of long frames: line %u clock %u, the beam is at %u and %u",
                 (unsigned long)later[i], (unsigned)vpos, (unsigned)hpos,
                 (unsigned)now.vpos, (unsigned)now.hpos);
        check(text, known && vpos == now.vpos && hpos == now.hpos);
    }
}

int main(void)
{
    rigel_config_t cfg = { 0 };
    RigelContext *ctx;
    rigel_u32 before, after;

    cfg.video_std = RIGEL_VIDEO_PAL;
    cfg.chipset_model = RIGEL_CHIPSET_OCS;
    ctx = rigel_create(&cfg);
    if (ctx == NULL)
        return 1;

    run_to_frame_start(ctx);
    frames_are(ctx, "after a reset", SHORT_FRAME);

    rigel_custom_write16(ctx, VPOSW, 0x8000u);
    check("VPOSW sets the bit at once", long_bit(ctx));
    frames_are(ctx, "with the bit set in VPOSW", LONG_FRAME);

    rigel_custom_write16(ctx, BPLCON0, 0x0200u);
    frames_are(ctx, "after a BPLCON0 without LACE", LONG_FRAME);

    check("the vertical blank comes every 313 lines",
          vertb_period(ctx) == LONG_FRAME * LINE_CLOCKS);
    run_to_frame_start(ctx);
    before = line_counter(ctx);
    (void)frame_lines(ctx, NULL);
    after = line_counter(ctx);
    check("CIA-B counts the 313 lines of a long frame", ((after - before) & 0xffffffu) == LONG_FRAME);
    positions_follow(ctx);
    run_to_frame_start(ctx);

    /* interlace flips the bit, and leaves it as it is when it goes */
    rigel_custom_write16(ctx, BPLCON0, 0x0204u);
    {
        unsigned first = frame_lines(ctx, NULL), second = frame_lines(ctx, NULL);

        check("with LACE a long and a short frame take turns",
              first + second == LONG_FRAME + SHORT_FRAME && first != second);
    }
    while (long_bit(ctx))
        (void)frame_lines(ctx, NULL);
    rigel_custom_write16(ctx, BPLCON0, 0x0200u);
    frames_are(ctx, "LACE taken away in a short frame", SHORT_FRAME);
    rigel_custom_write16(ctx, BPLCON0, 0x0204u);
    while (!long_bit(ctx))
        (void)frame_lines(ctx, NULL);
    rigel_custom_write16(ctx, BPLCON0, 0x0200u);
    frames_are(ctx, "LACE taken away in a long frame", LONG_FRAME);

    rigel_custom_write16(ctx, VPOSW, 0x0000u);
    check("VPOSW clears the bit at once", !long_bit(ctx));
    frames_are(ctx, "with the bit cleared in VPOSW", SHORT_FRAME);
    check("the vertical blank comes every 312 lines",
          vertb_period(ctx) == SHORT_FRAME * LINE_CLOCKS);

    rigel_destroy(ctx);
    if (failures == 0)
        printf("PASS the long frame bit is a latch without interlace\n");
    return failures != 0;
}
