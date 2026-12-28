/* Only bitplane DMA reads Chip RAM here. Check every word of each displayed
 * row without assuming which plane Agnus fetches first. */
#include "rigel/rigel.h"

#include <stdio.h>

enum {
    BPL1MOD = 0x108,
    BPL2MOD = 0x10a,
    FIRST_LINE = 0x30,
    STOP_LINE = 0x120,  /* OCS DIWSTOP $2099, exclusive */
    MAX_ROW_WORDS = 3 * 15
};

struct line_reads {
    unsigned count;
    rigel_u32 addr[MAX_ROW_WORDS];
};

static rigel_u16 ram_read16(void *opaque, rigel_u32 addr)
{
    static const rigel_u16 ram[0x4000] = { 0 };
    struct line_reads *reads = opaque;

    if (reads->count < MAX_ROW_WORDS)
        reads->addr[reads->count] = addr;
    reads->count++;
    return addr < sizeof(ram) ? ram[addr / 2u] : 0u;
}

static int check_line(const struct line_reads *reads, unsigned line, unsigned stride)
{
    unsigned base = (line - FIRST_LINE) * stride;
    bool seen[MAX_ROW_WORDS] = { false };
    unsigned i;

    if (reads->count > MAX_ROW_WORDS || reads->count != stride / 2u) {
        printf("FAIL line %u: %u DMA reads, expected %u\n",
               line, reads->count, stride / 2u);
        return 1;
    }
    for (i = 0; i < reads->count; ++i) {
        rigel_u32 addr = reads->addr[i];
        if (addr < base || addr >= base + stride || (addr & 1u) != 0u ||
            seen[(addr - base) / 2u]) {
            printf("FAIL line %u: unexpected or repeated address %u in row starting at %u\n",
                   line, (unsigned)addr, base);
            return 1;
        }
        seen[(addr - base) / 2u] = true;
    }
    return 0;
}

static int run_frame(rigel_u16 bplcon0, rigel_u16 start, rigel_u16 stop,
                     rigel_u16 modulo, unsigned stride)
{
    struct line_reads reads = { 0 };
    rigel_config_t cfg = { 0 };
    RigelContext *ctx;
    rigel_beam_geometry_t beam;
    unsigned line;
    int failed = 0;

    cfg.video_std = RIGEL_VIDEO_PAL;
    cfg.chip_ram.opaque = &reads;
    cfg.chip_ram.read16 = ram_read16;
    ctx = rigel_create(&cfg);
    if (ctx == NULL)
        return 1;

    rigel_custom_write16(ctx, RIGEL_REG_DIWSTRT, 0x3099u);
    rigel_custom_write16(ctx, RIGEL_REG_DIWSTOP, 0x2099u);
    rigel_custom_write16(ctx, RIGEL_REG_BPLCON0, bplcon0);
    rigel_custom_write16(ctx, RIGEL_REG_DDFSTRT, start);
    rigel_custom_write16(ctx, RIGEL_REG_DDFSTOP, stop);
    rigel_custom_write16(ctx, BPL1MOD, modulo);
    rigel_custom_write16(ctx, BPL2MOD, modulo);
    rigel_custom_write16(ctx, RIGEL_REG_BPL1PTH, 0u);
    rigel_custom_write16(ctx, RIGEL_REG_BPL1PTL, 0u);
    rigel_custom_write16(ctx, RIGEL_REG_BPL2PTH, 0u);
    rigel_custom_write16(ctx, RIGEL_REG_BPL2PTL, 30u);
    rigel_custom_write16(ctx, RIGEL_REG_BPL3PTH, 0u);
    rigel_custom_write16(ctx, RIGEL_REG_BPL3PTL, 60u);
    rigel_custom_write16(ctx, RIGEL_REG_DMACON,
                         RIGEL_SETCLR | RIGEL_DMACON_DMAEN | RIGEL_DMACON_BPLEN);

    beam = rigel_get_beam_geometry(ctx);
    if (beam.frame_lines < STOP_LINE) {
        printf("FAIL frame too short for the display window\n");
        rigel_destroy(ctx);
        return 1;
    }
    for (line = 0; line < beam.frame_lines; ++line) {
        reads.count = 0;
        rigel_step(ctx, beam.line_clocks);
        if (!failed && line >= FIRST_LINE && line < STOP_LINE)
            failed = check_line(&reads, line, stride);
    }
    rigel_destroy(ctx);
    return failed;
}

int main(void)
{
    int failed = run_frame(0x1200u, 0x0038u, 0x00d0u, 0u, 40u);
    failed |= run_frame(0x3200u, 0x004cu, 0x00b8u, 0x003cu, 90u);
    return failed;
}
