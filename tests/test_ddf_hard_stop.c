/* Agnus stops the bitplane fetch at $D8 whatever DDFSTOP says. With a modulo of
 * zero the rows follow each other in memory, so every line must read exactly
 * the words of its own row: one word too many moves every later line. Only
 * bitplane DMA reads Chip RAM here. */
#include "rigel/rigel.h"

#include <stdio.h>
#include <string.h>

enum {
    BPL1MOD = 0x108,
    BPL2MOD = 0x10a,
    FIRST_LINE = 0x30,
    STOP_LINE = 0x120,      /* OCS DIWSTOP $2099, exclusive */
    PLANE_BYTES = 0x8000,   /* each plane has its own part of memory */
    MAX_PLANES = 4,
    MAX_WORDS = 64
};

struct setup {
    const char *name;
    rigel_u16 bplcon0, start, stop;
    unsigned planes, words;         /* expected words of each plane, every line */
};

struct line_reads {
    unsigned row_start;             /* in bytes from the start of each plane */
    unsigned outside;
    unsigned count[MAX_PLANES];
    bool seen[MAX_PLANES][MAX_WORDS];
};

static rigel_u16 ram_read16(void *opaque, rigel_u32 addr)
{
    struct line_reads *reads = opaque;
    unsigned plane = addr / PLANE_BYTES;
    unsigned word = (addr % PLANE_BYTES - reads->row_start) / 2u;

    if (plane >= MAX_PLANES || addr % PLANE_BYTES < reads->row_start ||
        word >= MAX_WORDS || reads->seen[plane][word]) {
        reads->outside++;
    } else {
        reads->seen[plane][word] = true;
        reads->count[plane]++;
    }
    return 0u;
}

static int check_line(const struct line_reads *reads, const struct setup *s, unsigned line)
{
    unsigned p, w;

    for (p = 0; p < MAX_PLANES; ++p) {
        unsigned expected = p < s->planes ? s->words : 0u;

        if (reads->count[p] != expected || reads->outside != 0u) {
            printf("FAIL %s: line %u plane %u reads %u words of its row, expected %u, "
                   "and the line %u words elsewhere\n",
                   s->name, line, p + 1u, reads->count[p], expected, reads->outside);
            return 1;
        }
        for (w = 0; w < expected; ++w) {
            if (!reads->seen[p][w]) {
                printf("FAIL %s: line %u plane %u misses word %u\n", s->name, line, p + 1u, w);
                return 1;
            }
        }
    }
    return 0;
}

static int run_frame(const struct setup *s)
{
    struct line_reads reads = { 0 };
    rigel_config_t cfg = { 0 };
    RigelContext *ctx;
    rigel_beam_geometry_t beam;
    unsigned line, p;
    int failed = 0;

    cfg.video_std = RIGEL_VIDEO_PAL;
    cfg.chip_ram.opaque = &reads;
    cfg.chip_ram.read16 = ram_read16;
    ctx = rigel_create(&cfg);
    if (ctx == NULL)
        return 1;

    rigel_custom_write16(ctx, RIGEL_REG_DIWSTRT, 0x3099u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTOP, 0x2099u);
    rigel_custom_write16(ctx, RIGEL_REG_BPLCON0, s->bplcon0);
    rigel_custom_write16(ctx, RIGEL_REG_DDFSTRT, s->start);
    rigel_custom_write16(ctx, RIGEL_REG_DDFSTOP, s->stop);
    rigel_custom_write16(ctx, BPL1MOD, 0u);
    rigel_custom_write16(ctx, BPL2MOD, 0u);
    for (p = 0; p < s->planes; ++p) {
        rigel_u32 addr = p * PLANE_BYTES;

        rigel_custom_write16(ctx, RIGEL_REG_BPL1PTH + p * 4u, (rigel_u16)(addr >> 16));
        rigel_custom_write16(ctx, RIGEL_REG_BPL1PTL + p * 4u, (rigel_u16)addr);
    }
    rigel_custom_write16(ctx, RIGEL_REG_DMACON,
                         RIGEL_SETCLR | RIGEL_DMACON_DMAEN | RIGEL_DMACON_BPLEN);

    beam = rigel_get_beam_geometry(ctx);
    for (line = 0; line < STOP_LINE; ++line) {
        memset(&reads, 0, sizeof(reads));
        if (line > FIRST_LINE)
            reads.row_start = (line - FIRST_LINE) * s->words * 2u;
        rigel_step(ctx, beam.line_clocks);
        if (!failed && line >= FIRST_LINE)
            failed = check_line(&reads, s, line);
    }
    rigel_destroy(ctx);
    if (!failed)
        printf("PASS %s\n", s->name);
    return failed;
}

int main(void)
{
    static const struct setup setups[] = {
        { "low resolution, stop at the limit",      0x4200u, 0x0020u, 0x00d8u, 4u, 24u },
        { "low resolution, stop past the limit",    0x4200u, 0x0020u, 0x00e0u, 4u, 24u },
        { "low resolution, stop at $FC",            0x1200u, 0x0038u, 0x00fcu, 1u, 21u },
        { "high resolution, stop at the limit",     0xa200u, 0x0038u, 0x00d8u, 2u, 42u },
        { "high resolution, stop past the limit",   0xa200u, 0x0038u, 0x00e0u, 2u, 42u },
    };
    unsigned i;
    int failed = 0;

    for (i = 0; i < sizeof(setups) / sizeof(setups[0]); ++i)
        failed |= run_frame(&setups[i]);
    return failed;
}
