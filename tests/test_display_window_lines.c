/*
 * The display window is two flip-flops, not a rectangle.
 *
 * The vertical one opens on the line DIWSTRT names and closes on the line
 * DIWSTOP names; the horizontal one does the same on every line. A program
 * may write both registers as often as it likes while the frame is drawn, and
 * outside the window the border shows colour 0. The raster frame keeps the
 * same lines and columns whatever the program does.
 *
 * Each case below is what a real program writes, frame after frame. The one
 * bitplane reads all ones, so inside the window every pixel is colour 1.
 * The last case has no plane at all, and three sprites: the window gates them
 * as it gates the planes.
 */
#include "agnus/mmio/agnus_regs.h"
#include "rigel/rigel.h"

#include <stdio.h>

#define COLOR00 0x180u
#define COLOR01 0x182u
#define COLOR17 0x1a2u
#define COLOR21 0x1aau
#define COLOR25 0x1b2u
#define SPRPOS(n)  (0x140u + 8u * (n))
#define SPRCTL(n)  (0x142u + 8u * (n))
#define SPRDATA(n) (0x144u + 8u * (n))
#define SPRDATB(n) (0x146u + 8u * (n))

struct machine {
    RigelContext *ctx;
};

struct write {
    unsigned  line;
    rigel_u32 reg;
    rigel_u16 value;
};

struct point {
    unsigned line;
    unsigned column;        /* low resolution pixels, as DIWSTRT counts them */
    int      inside;
};

static rigel_u16 ram_read16(void *opaque, rigel_u32 addr)
{
    (void)opaque;
    (void)addr;
    return 0xffffu;
}

static void ram_write16(void *opaque, rigel_u32 addr, rigel_u16 value)
{
    (void)opaque;
    (void)addr;
    (void)value;
}

static void run_to(struct machine *m, unsigned line, unsigned column)
{
    for (;;) {
        rigel_beam_geometry_t beam = rigel_get_beam_geometry(m->ctx);

        if (beam.vpos == line && beam.hpos >= column)
            return;
        rigel_step(m->ctx, 1);
    }
}

/* Three frames of the same writes, then on to the end of the last of them. */
static void play(struct machine *m, const struct write *writes, unsigned count)
{
    unsigned frame, i;

    for (frame = 0; frame < 3u; ++frame) {
        run_to(m, 311u, 0u);
        for (i = 0; i < count; ++i) {
            run_to(m, writes[i].line, 4u);
            rigel_custom_write16(m->ctx, writes[i].reg, writes[i].value);
        }
    }
    run_to(m, 311u, 0u);
    run_to(m, 20u, 0u);
}

static int check(struct machine *m, const char *name,
                 const struct point *points, unsigned count)
{
    rigel_frame_t frame;
    const rigel_u32 *pixels;
    rigel_u32 border;
    unsigned i;
    int failed = 0;

    if (!rigel_get_raster_frame(m->ctx, &frame) || frame.pixels == NULL) {
        printf("FAIL %s: no raster frame\n", name);
        return 1;
    }
    if (frame.width != 768u || frame.height != 286u) {
        printf("FAIL %s: the raster frame is %ux%u, expected 768x286\n",
               name, (unsigned)frame.width, (unsigned)frame.height);
        return 1;
    }

    pixels = (const rigel_u32 *)frame.pixels;
    border = pixels[2u * frame.width + 8u];         /* line 28, far left */
    if ((border & 0x00ffff00u) != 0u || (border & 0x000000ffu) == 0u) {
        printf("FAIL %s: the border is %06x, expected the blue of colour 0\n",
               name, (unsigned)(border & 0x00ffffffu));
        failed = 1;
    }

    for (i = 0; i < count; ++i) {
        rigel_u32 pixel = pixels[(points[i].line - 26u) * frame.width +
                                 (points[i].column - 96u) * 2u];
        int inside = pixel != border;

        if (inside != points[i].inside) {
            printf("FAIL %s: line %u column $%03x is %s the window\n", name,
                   points[i].line, points[i].column, inside ? "inside" : "outside");
            failed = 1;
        }
    }
    if (!failed)
        printf("PASS %s\n", name);
    return failed;
}

#define COUNT(a) ((unsigned)(sizeof(a) / sizeof((a)[0])))

/* A window eight lines high: one row of text and nothing else. */
static int eight_lines(struct machine *m)
{
    static const struct write writes[] = {
        {   0u, AGNUS_DIWSTRT, 0xa87fu }, { 0u, AGNUS_DIWSTOP, 0xb0c1u },
        {   0u, AGNUS_BPLCON0, 0x1200u },
    };
    static const struct point points[] = {
        { 100u, 0x090u, 0 }, { 167u, 0x090u, 0 }, { 168u, 0x090u, 1 },
        { 175u, 0x090u, 1 }, { 176u, 0x090u, 0 }, { 200u, 0x090u, 0 },
        { 170u, 0x07eu, 0 }, { 170u, 0x07fu, 1 },
    };

    play(m, writes, COUNT(writes));
    return check(m, "a window eight lines high", points, COUNT(points));
}

/* Three bands with their own left and right edges; the last line is $30,
 * which is line 304. The stop of the second band, $1D3, is past the end of the
 * line: the window it leaves open begins the first line of the third. */
static int three_bands(struct machine *m)
{
    static const struct write writes[] = {
        {   0u, AGNUS_DIWSTRT, 0x2979u }, {   0u, AGNUS_DIWSTOP, 0x30b9u },
        {   0u, AGNUS_BPLCON0, 0x1200u },
        { 212u, AGNUS_DIWSTRT, 0x2973u }, { 212u, AGNUS_DIWSTOP, 0x29d3u },
        { 242u, AGNUS_DIWSTRT, 0x2981u }, { 242u, AGNUS_DIWSTOP, 0x30c1u },
    };
    static const struct point points[] = {
        {  40u, 0x090u, 0 }, {  41u, 0x090u, 1 },
        { 100u, 0x075u, 0 }, { 100u, 0x07bu, 1 }, { 100u, 0x1b8u, 1 }, { 100u, 0x1bau, 0 },
        { 211u, 0x075u, 0 }, { 212u, 0x075u, 1 }, { 220u, 0x075u, 1 }, { 220u, 0x1d0u, 1 },
        { 241u, 0x075u, 1 }, { 242u, 0x075u, 1 }, { 243u, 0x075u, 0 },
        { 250u, 0x07bu, 0 }, { 250u, 0x085u, 1 }, { 250u, 0x1c2u, 0 },
        { 300u, 0x085u, 1 }, { 303u, 0x085u, 1 }, { 304u, 0x085u, 0 },
    };

    play(m, writes, COUNT(writes));
    return check(m, "three bands in a frame, last line $30", points, COUNT(points));
}

/* The window the picture uses, then one that shows nothing once the planes
 * are off. The picture must stay where the first puts it. */
static int second_window_below(struct machine *m)
{
    static const struct write writes[] = {
        {   0u, AGNUS_DIWSTRT, 0x3a81u }, {   0u, AGNUS_DIWSTOP, 0xf8c1u },
        {  40u, AGNUS_BPLCON0, 0x1200u },
        { 250u, AGNUS_BPLCON0, 0x0200u },
        { 251u, AGNUS_DIWSTRT, 0xfff1u }, { 251u, AGNUS_DIWSTOP, 0x183fu },
    };
    static const struct point points[] = {
        {  57u, 0x090u, 0 }, {  58u, 0x090u, 1 }, { 100u, 0x07bu, 0 },
        { 100u, 0x081u, 1 }, { 100u, 0x1c0u, 1 }, { 100u, 0x1c1u, 0 },
        { 247u, 0x090u, 1 }, { 248u, 0x090u, 0 }, { 270u, 0x100u, 0 },
    };

    play(m, writes, COUNT(writes));
    return check(m, "a second window below the picture", points, COUNT(points));
}

/* DIWSTRT written again once the window is open moves nothing. */
static int start_written_while_open(struct machine *m)
{
    static const struct write writes[] = {
        {  16u, AGNUS_BPLCON0, 0x1200u },
        {  16u, AGNUS_DIWSTRT, 0x5281u }, {  16u, AGNUS_DIWSTOP, 0x04c1u },
        { 202u, AGNUS_DIWSTRT, 0xb381u }, { 202u, AGNUS_DIWSTOP, 0x06c1u },
        { 250u, AGNUS_DIWSTRT, 0xe581u },
    };
    static const struct point points[] = {
        {  81u, 0x090u, 0 }, {  82u, 0x090u, 1 }, { 150u, 0x090u, 1 },
        { 230u, 0x090u, 1 }, { 259u, 0x090u, 1 }, { 261u, 0x090u, 1 },
        { 262u, 0x090u, 0 }, { 300u, 0x090u, 0 },
    };

    play(m, writes, COUNT(writes));
    return check(m, "the first line written again while the window is open", points, COUNT(points));
}

/* A stop past the last column, $1C7, is never reached: the window stays open
 * from one line to the next and has no left edge, whatever DIWSTRT says,
 * up to the line whose stop closes it. */
static int stop_past_the_line(struct machine *m)
{
    static const struct write writes[] = {
        {   0u, AGNUS_DIWSTRT, 0x28c2u }, {   0u, AGNUS_DIWSTOP, 0x32c1u },
        {   0u, AGNUS_BPLCON0, 0x1200u },
        { 100u, AGNUS_DIWSTOP, 0x32efu },
        { 200u, AGNUS_DIWSTOP, 0x32c1u },
    };
    static const struct point points[] = {
        {  60u, 0x090u, 0 }, {  60u, 0x0c1u, 0 }, {  60u, 0x0c2u, 1 }, {  60u, 0x1c1u, 0 },
        { 100u, 0x090u, 0 }, { 100u, 0x0c2u, 1 }, { 100u, 0x1c5u, 1 },
        { 101u, 0x090u, 1 }, { 150u, 0x090u, 1 }, { 150u, 0x0c2u, 1 }, { 199u, 0x090u, 1 },
        { 200u, 0x090u, 1 }, { 200u, 0x1c1u, 0 },
        { 201u, 0x090u, 0 }, { 201u, 0x0c2u, 1 }, { 201u, 0x1c1u, 0 },
    };

    play(m, writes, COUNT(writes));
    return check(m, "a stop past the end of the line", points, COUNT(points));
}

/* Sixteen pixels of sprite on lines first to last, from column on. */
#define SPRITE(n, first, last, column) \
    { 0u, SPRPOS(n), (rigel_u16)((((first) & 0xffu) << 8) | ((column) >> 1)) }, \
    { 0u, SPRCTL(n), (rigel_u16)(((((last) + 1u) & 0xffu) << 8) | ((((first) >> 8) & 1u) << 2) | \
                                 (((((last) + 1u) >> 8) & 1u) << 1) | ((column) & 1u)) }, \
    { 0u, SPRDATB(n), 0x0000u }, \
    { 0u, SPRDATA(n), 0xffffu }

/* One sprite inside the window, one to its left, one below it: only the
 * first can be seen. */
static int sprites_outside(struct machine *m)
{
    static const struct write writes[] = {
        {   0u, AGNUS_DIWSTRT, 0x2c81u }, { 0u, AGNUS_DIWSTOP, 0xf4c1u },
        {   0u, AGNUS_BPLCON0, 0x0200u },
        SPRITE(0u, 100u, 109u, 0x100u),
        SPRITE(2u, 120u, 129u, 0x068u),
        SPRITE(4u, 250u, 259u, 0x100u),
    };
    static const struct point points[] = {
        { 105u, 0x104u, 1 }, {  99u, 0x104u, 0 }, { 105u, 0x0f0u, 0 },
        { 125u, 0x06cu, 0 }, { 125u, 0x090u, 0 },
        { 255u, 0x104u, 0 },
    };

    play(m, writes, COUNT(writes));
    return check(m, "sprites outside the window", points, COUNT(points));
}

int main(void)
{
    static struct machine m;
    rigel_config_t cfg = { 0 };
    int failed = 0;

    cfg.chip_ram.opaque = &m;
    cfg.chip_ram.read16 = ram_read16;
    cfg.chip_ram.write16 = ram_write16;
    cfg.video_std = RIGEL_VIDEO_PAL;
    m.ctx = rigel_create(&cfg);
    if (m.ctx == NULL)
        return 1;

#if defined(RIGEL_ENABLE_RASTER_FRAME) && !RIGEL_ENABLE_RASTER_FRAME
    {
        /* Built without the raster frame: all there is to check is that the
         * call says so and leaves the frame alone. */
        rigel_frame_t frame = { 0 };
        bool got = rigel_get_raster_frame(m.ctx, &frame);

        failed = got || frame.pixels != NULL || frame.width != 0u;
        printf("%s no raster frame in this build\n", failed ? "FAIL" : "PASS");
        rigel_destroy(m.ctx);
        return failed;
    }
#endif

    /* One low resolution plane fetched over the whole width of the line. */
    rigel_custom_write16(m.ctx, AGNUS_DDFSTRT, 0x0030u);
    rigel_custom_write16(m.ctx, AGNUS_DDFSTOP, 0x00d8u);
    rigel_custom_write16(m.ctx, COLOR00, 0x0008u);
    rigel_custom_write16(m.ctx, COLOR01, 0x0fffu);
    rigel_custom_write16(m.ctx, COLOR17, 0x0f00u);
    rigel_custom_write16(m.ctx, COLOR21, 0x0f00u);
    rigel_custom_write16(m.ctx, COLOR25, 0x0f00u);
    rigel_custom_write16(m.ctx, AGNUS_DMACON, 0x8000u | 0x0200u | 0x0100u);

    failed |= eight_lines(&m);
    failed |= three_bands(&m);
    failed |= second_window_below(&m);
    failed |= start_written_while_open(&m);
    failed |= stop_past_the_line(&m);
    failed |= sprites_outside(&m);

    rigel_destroy(m.ctx);
    return failed;
}
