/*
 * The first pixel of a blitter line is written where BLTDPT points.
 *
 * In line mode the blitter reads each word of the line through BLTCPT and
 * writes it back through BLTDPT, and after the first pixel the destination
 * follows the line. Programs normally load both pointers with the same
 * address. One that fills what it draws does not: it draws every edge from
 * the top down with one dot per row, and points BLTDPT at a spare word, so
 * the first pixel of each edge lands there and not in the picture. Two edges
 * that meet at a corner then leave one pixel on that row, an edge that runs
 * along a row leaves none, and the area fill finds an even number of pixels
 * on every row.
 */
#include "agnus/blitter/blitter.h"
#include "agnus/mmio/agnus_regs.h"
#include "rigel/rigel.h"

#include <stdio.h>
#include <string.h>

#define BITMAP     0x0100u
#define ROW_BYTES  4u
#define ROWS       8u
#define SPARE      0x0400u
#define ONE_DOT    0x0002u

struct machine {
    RigelContext *ctx;
    rigel_u16     ram[0x1000];
};

static rigel_u16 ram_read16(void *opaque, rigel_u32 addr)
{
    return ((struct machine *)opaque)->ram[(addr >> 1) & 0xfffu];
}

static void ram_write16(void *opaque, rigel_u32 addr, rigel_u16 value)
{
    ((struct machine *)opaque)->ram[(addr >> 1) & 0xfffu] = value;
}

static rigel_u16 word(const struct machine *m, unsigned row, unsigned index)
{
    return m->ram[(BITMAP + row * ROW_BYTES + index * 2u) >> 1];
}

static int run_blit(struct machine *m)
{
    for (unsigned i = 0; i < 100000u; i++) {
        if ((rigel_custom_read16(m->ctx, 0x002u) & AGNUS_DMACON_BBUSY) == 0u)
            return 0;
        rigel_step(m->ctx, 1);
    }
    return 1;
}

static void pointer(struct machine *m, unsigned reg, rigel_u32 value)
{
    rigel_custom_write16(m->ctx, reg, (rigel_u16)(value >> 16));
    rigel_custom_write16(m->ctx, reg + 2u, (rigel_u16)value);
}

/* A line from (x0, y0) to (x1, y1), drawn by exclusive or. */
static int line(struct machine *m, int x0, int y0, int x1, int y1, rigel_u16 mode, rigel_u32 destination)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int longer = dx >= dy ? dx : dy;
    int shorter = dx >= dy ? dy : dx;
    rigel_u16 con1 = (rigel_u16)(0x0001u | mode);

    if (dx >= dy)
        con1 |= (rigel_u16)(0x0010u | (y1 < y0 ? 0x0008u : 0u) | (x1 < x0 ? 0x0004u : 0u));
    else
        con1 |= (rigel_u16)((x1 < x0 ? 0x0008u : 0u) | (y1 < y0 ? 0x0004u : 0u));
    if (2 * shorter < longer)
        con1 |= 0x0040u;

    rigel_custom_write16(m->ctx, AGNUS_BLTCON0, (rigel_u16)(((unsigned)x0 & 15u) << 12 | 0x0b4au));
    rigel_custom_write16(m->ctx, AGNUS_BLTCON1, con1);
    rigel_custom_write16(m->ctx, AGNUS_BLTAFWM, 0xffffu);
    rigel_custom_write16(m->ctx, AGNUS_BLTALWM, 0xffffu);
    rigel_custom_write16(m->ctx, AGNUS_BLTADAT, 0x8000u);
    rigel_custom_write16(m->ctx, AGNUS_BLTBDAT, 0xffffu);
    pointer(m, AGNUS_BLTAPTH, (rigel_u32)(rigel_u16)(4 * shorter - 2 * longer));
    rigel_custom_write16(m->ctx, AGNUS_BLTAMOD, (rigel_u16)(4 * (shorter - longer)));
    rigel_custom_write16(m->ctx, AGNUS_BLTBMOD, (rigel_u16)(4 * shorter));
    rigel_custom_write16(m->ctx, AGNUS_BLTCMOD, ROW_BYTES);
    rigel_custom_write16(m->ctx, AGNUS_BLTDMOD, ROW_BYTES);
    pointer(m, AGNUS_BLTCPTH, BITMAP + (unsigned)y0 * ROW_BYTES + ((unsigned)x0 >> 4) * 2u);
    pointer(m, AGNUS_BLTDPTH, destination ? destination : BITMAP + (unsigned)y0 * ROW_BYTES + ((unsigned)x0 >> 4) * 2u);
    rigel_custom_write16(m->ctx, AGNUS_BLTSIZE, (rigel_u16)(((unsigned)longer + 1u) << 6 | 2u));
    return run_blit(m);
}

/* Fill the bitmap from the right, the edges not included on the left. */
static int fill(struct machine *m)
{
    rigel_u32 last = BITMAP + ROWS * ROW_BYTES - 2u;

    rigel_custom_write16(m->ctx, AGNUS_BLTCON0, 0x09f0u);
    rigel_custom_write16(m->ctx, AGNUS_BLTCON1, 0x0012u);
    rigel_custom_write16(m->ctx, AGNUS_BLTAMOD, 0u);
    rigel_custom_write16(m->ctx, AGNUS_BLTDMOD, 0u);
    pointer(m, AGNUS_BLTAPTH, last);
    pointer(m, AGNUS_BLTDPTH, last);
    rigel_custom_write16(m->ctx, AGNUS_BLTSIZE, (rigel_u16)(ROWS << 6 | (ROW_BYTES / 2u)));
    return run_blit(m);
}

static int rows_are(const struct machine *m, const char *name, const rigel_u16 *expected)
{
    int failed = 0;

    for (unsigned row = 0; row < ROWS; row++) {
        if (word(m, row, 0) != expected[row] || word(m, row, 1) != 0u) {
            printf("FAIL %s: row %u is %04x %04x, expected %04x 0000\n",
                   name, row, word(m, row, 0), word(m, row, 1), expected[row]);
            failed = 1;
        }
    }
    if (!failed)
        printf("PASS %s\n", name);
    return failed;
}

/* Four pixels down from (3, 0), the destination on a spare word. */
static int first_pixel_elsewhere(struct machine *m)
{
    static const rigel_u16 expected[ROWS] = { 0x0000u, 0x1000u, 0x1000u, 0x1000u };
    int failed;

    memset(m->ram, 0, sizeof(m->ram));
    if (line(m, 3, 0, 3, 3, 0u, SPARE)) {
        printf("FAIL the first pixel elsewhere: the blit did not end\n");
        return 1;
    }
    failed = rows_are(m, "the first pixel goes where BLTDPT points", expected);
    if (m->ram[SPARE >> 1] != 0x1000u) {
        printf("FAIL the spare word is %04x, expected 1000\n", m->ram[SPARE >> 1]);
        failed = 1;
    }
    return failed;
}

/* The same line with both pointers on the line: all four pixels. */
static int first_pixel_on_the_line(struct machine *m)
{
    static const rigel_u16 expected[ROWS] = { 0x1000u, 0x1000u, 0x1000u, 0x1000u };

    memset(m->ram, 0, sizeof(m->ram));
    if (line(m, 3, 0, 3, 3, 0u, 0u)) {
        printf("FAIL the first pixel on the line: the blit did not end\n");
        return 1;
    }
    return rows_are(m, "with BLTDPT on the line the first pixel is drawn", expected);
}

/* A triangle, (1, 1) (1, 6) (9, 6): its three edges, then the fill. */
static int filled_triangle(struct machine *m)
{
    static const rigel_u16 edges[ROWS] = {
        0x0000u, 0x0000u, 0x6000u, 0x4800u, 0x4400u, 0x4100u, 0x4040u, 0x0000u
    };
    static const rigel_u16 filled[ROWS] = {
        0x0000u, 0x0000u, 0x2000u, 0x3800u, 0x3c00u, 0x3f00u, 0x3fc0u, 0x0000u
    };
    int failed;

    memset(m->ram, 0, sizeof(m->ram));
    if (line(m, 1, 1, 1, 6, ONE_DOT, SPARE) || line(m, 1, 1, 9, 6, ONE_DOT, SPARE) ||
        line(m, 1, 6, 9, 6, ONE_DOT, SPARE)) {
        printf("FAIL the triangle: a line did not end\n");
        return 1;
    }
    failed = rows_are(m, "three edges leave two pixels on each row", edges);
    if (fill(m)) {
        printf("FAIL the triangle: the fill did not end\n");
        return 1;
    }
    failed |= rows_are(m, "the fill stays inside the triangle", filled);
    return failed;
}

int main(void)
{
    static struct machine m;
    rigel_config_t cfg = { 0 };
    int failed = 0;

    cfg.chip_ram.opaque = &m;
    cfg.chip_ram.read16 = ram_read16;
    cfg.chip_ram.write16 = ram_write16;
    m.ctx = rigel_create(&cfg);
    if (m.ctx == NULL)
        return 1;
    rigel_custom_write16(m.ctx, AGNUS_DMACON, 0x8000u | 0x0200u | 0x0040u);

    failed |= first_pixel_elsewhere(&m);
    failed |= first_pixel_on_the_line(&m);
    failed |= filled_triangle(&m);

    rigel_destroy(m.ctx);
    return failed;
}
