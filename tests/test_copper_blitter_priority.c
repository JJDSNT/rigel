/*
 * The copper keeps its place on the bus while the blitter runs.
 *
 * On the machine the copper has priority over the blitter: a copper list
 * that waits for a line and then loads the bitplane pointers does so on
 * that line, whether or not a blit is in progress. A program that clears
 * a screen with the blitter from its vertical blank handler relies on it.
 */
#include "agnus/agnus_state.h"
#include "agnus/mmio/agnus_regs.h"
#include "rigel/rigel.h"

#include <stdio.h>

#define LIST        0x1000u
#define WAIT_LINE   27u
#define BLIT_LINE   3u

struct machine {
    RigelContext *ctx;
    rigel_u16     ram[0x10000];
    int           armed;
    int           move_line;
};

static rigel_u16 ram_read16(void *opaque, rigel_u32 addr)
{
    struct machine *m = (struct machine *)opaque;

    /* The first MOVE after the WAIT. */
    if (m->armed && m->move_line < 0 && addr == LIST + 4u && m->ctx != NULL)
        m->move_line = (int)rigel_get_beam_geometry(m->ctx).vpos;
    return m->ram[(addr >> 1) & 0xffffu];
}

static void ram_write16(void *opaque, rigel_u32 addr, rigel_u16 value)
{
    struct machine *m = (struct machine *)opaque;

    m->ram[(addr >> 1) & 0xffffu] = value;
}

static void run_to_line(struct machine *m, unsigned line)
{
    while (rigel_get_beam_geometry(m->ctx).vpos != line)
        rigel_step(m->ctx, 1);
}

int main(void)
{
    static struct machine m;
    rigel_config_t cfg = { 0 };
    rigel_u16 *list = &m.ram[LIST >> 1];
    int busy_at_move = 0;
    int failed = 0;

    m.move_line = -1;
    cfg.chip_ram.opaque = &m;
    cfg.chip_ram.read16 = ram_read16;
    cfg.chip_ram.write16 = ram_write16;
    m.ctx = rigel_create(&cfg);
    if (m.ctx == NULL)
        return 1;

    list[0] = (rigel_u16)((WAIT_LINE << 8) | 0x01u);   /* WAIT line 27 */
    list[1] = 0xfffeu;
    list[2] = AGNUS_BPL1PTH;
    list[3] = 0x0001u;
    list[4] = AGNUS_BPL1PTH + 2u;
    list[5] = 0x2000u;
    list[6] = 0xffffu;                                 /* end of list */
    list[7] = 0xfffeu;

    rigel_custom_write16(m.ctx, AGNUS_COP1LCH, 0x0000u);
    rigel_custom_write16(m.ctx, AGNUS_COP1LCH + 2u, LIST);
    rigel_custom_write16(m.ctx, AGNUS_DMACON, 0x8000u | 0x0200u | 0x0080u | 0x0040u);

    /* A whole frame, so the list restarts at the vertical blank. */
    run_to_line(&m, 200u);
    run_to_line(&m, BLIT_LINE);

    /* Clear 290 lines of 22 words: it lasts well past line 27. */
    m.armed = 1;
    rigel_custom_write16(m.ctx, AGNUS_BLTCON0, 0x0100u);
    rigel_custom_write16(m.ctx, AGNUS_BLTCON0 + 2u, 0x0000u);
    rigel_custom_write16(m.ctx, AGNUS_BLTDPTH, 0x0000u);
    rigel_custom_write16(m.ctx, AGNUS_BLTDPTL, 0x4000u);
    rigel_custom_write16(m.ctx, AGNUS_BLTSIZE, 0x4896u);

    while (m.move_line < 0 && rigel_get_beam_geometry(m.ctx).vpos < 200u)
        rigel_step(m.ctx, 1);
    busy_at_move = (rigel_custom_read16(m.ctx, 0x002) & AGNUS_DMACON_BBUSY) != 0;

    if (m.move_line != (int)WAIT_LINE) {
        printf("FAIL copper MOVE after WAIT line %u fetched on line %d\n", WAIT_LINE, m.move_line);
        failed = 1;
    }
    if (!busy_at_move && m.move_line == (int)WAIT_LINE) {
        printf("FAIL the blit ended before the copper's line: the test proves nothing\n");
        failed = 1;
    }
    if (!failed)
        printf("PASS copper MOVE fetched on line %d with the blitter busy\n", m.move_line);

    rigel_destroy(m.ctx);
    return failed;
}
