/*
 * What a copper instruction costs on the bus.
 *
 * The copper reads one word in a bus cycle and has every second colour
 * clock: a MOVE reads its two words two clocks apart and writes the
 * register with the second, so MOVEs in a row follow one another every
 * four clocks. A WAIT that is already true costs eight, and so does a
 * SKIP; the MOVE a SKIP skips is still read, and takes its four clocks.
 * A list that changes a colour several times along a line counts on these
 * distances. After the vertical blank the list starts again at the top of
 * line 0.
 */
#include "agnus/agnus_state.h"
#include "agnus/mmio/agnus_regs.h"
#include "rigel/rigel.h"

#include <stdio.h>

#define LIST      0x1000u
#define LINE      40u
#define COLUMN    0x40u
#define WORDS     24u

struct machine {
    RigelContext *ctx;
    rigel_u16     ram[0x10000];
    int           armed;
    int           line[WORDS];
    int           column[WORDS];
};

static rigel_u16 ram_read16(void *opaque, rigel_u32 addr)
{
    struct machine *m = (struct machine *)opaque;
    rigel_u32 word = (addr - LIST) >> 1;

    if (m->armed && m->ctx != NULL && addr >= LIST && word < WORDS && m->line[word] < 0) {
        rigel_beam_geometry_t beam = rigel_get_beam_geometry(m->ctx);

        m->line[word] = (int)beam.vpos;
        m->column[word] = (int)beam.hpos;
    }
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

static int failed;

static void check(const char *what, int got, int want)
{
    if (got != want) {
        printf("FAIL %s: %d, expected %d\n", what, got, want);
        failed = 1;
    }
}

int main(void)
{
    static struct machine m;
    rigel_config_t cfg = { 0 };
    rigel_u16 *list = &m.ram[LIST >> 1];
    unsigned i;

    for (i = 0; i < WORDS; ++i)
        m.line[i] = -1;
    cfg.chip_ram.opaque = &m;
    cfg.chip_ram.read16 = ram_read16;
    cfg.chip_ram.write16 = ram_write16;
    m.ctx = rigel_create(&cfg);
    if (m.ctx == NULL)
        return 1;

    list[0] = (rigel_u16)((LINE << 8) | COLUMN | 0x01u);   /* WAIT line 40, column 0x40 */
    list[1] = 0xfffeu;
    for (i = 0; i < 4u; ++i) {                             /* four MOVEs to COLOR00 */
        list[2u + i * 2u] = 0x0180u;
        list[3u + i * 2u] = (rigel_u16)(i + 1u);
    }
    list[10] = (rigel_u16)((LINE << 8) | 0x20u | 0x01u);   /* WAIT for a column already passed */
    list[11] = 0xfffeu;
    list[12] = 0x0180u;
    list[13] = 0x0005u;
    list[14] = (rigel_u16)((LINE << 8) | 0x20u | 0x01u);   /* SKIP, true: the column is passed */
    list[15] = 0xffffu;
    list[16] = AGNUS_DMACON & 0x01feu;                     /* skipped: bitplane DMA stays off */
    list[17] = 0x8100u;
    list[18] = 0x0180u;
    list[19] = 0x0007u;
    list[20] = 0xc801u;                                    /* SKIP, false: line 200 is far */
    list[21] = 0xffffu;
    list[22] = 0x0180u;
    list[23] = 0x0008u;
    list[24] = 0xffffu;                                    /* end of list */
    list[25] = 0xfffeu;

    rigel_custom_write16(m.ctx, AGNUS_COP1LCH, 0x0000u);
    rigel_custom_write16(m.ctx, AGNUS_COP1LCH + 2u, LIST);
    rigel_custom_write16(m.ctx, AGNUS_DMACON, 0x8000u | 0x0200u | 0x0080u);

    run_to_line(&m, 200u);
    run_to_line(&m, 3u);
    run_to_line(&m, 200u);
    m.armed = 1;                                           /* the next frame, from its first clock */
    run_to_line(&m, 3u);
    run_to_line(&m, LINE + 2u);

    check("first word of the list after the vertical blank, line", m.line[0], 0);
    check("first word of the list after the vertical blank, column", m.column[0], 2);
    check("second word of the list after the vertical blank, column", m.column[1], 4);

    for (i = 2; i < WORDS; ++i) {
        if (m.line[i] != (int)LINE) {
            printf("FAIL word %u of the list read on line %d\n", i, m.line[i]);
            failed = 1;
        }
    }
    if (!failed) {
        for (i = 0; i < 4u; ++i) {
            unsigned w = 2u + i * 2u;

            check("the two words of a MOVE, clocks apart", m.column[w + 1u] - m.column[w], 2);
            check("a MOVE on an even clock", m.column[w] & 1, 0);
            if (i > 0)
                check("MOVE after MOVE, clocks apart", m.column[w] - m.column[w - 2u], 4);
        }
        check("first MOVE after the WAIT, column", m.column[2], (int)COLUMN);
        check("the WAIT after the MOVEs, clocks after the last one", m.column[10] - m.column[8], 4);
        check("MOVE after a WAIT already true, clocks after its first word", m.column[12] - m.column[10], 8);
        check("the SKIP after a MOVE, clocks after it", m.column[14] - m.column[12], 4);
        check("the MOVE a true SKIP skips, clocks after the SKIP", m.column[16] - m.column[14], 8);
        check("the skipped MOVE, its two words, clocks apart", m.column[17] - m.column[16], 2);
        check("MOVE after the skipped one, clocks after it", m.column[18] - m.column[16], 4);
        check("MOVE after a false SKIP, clocks after the SKIP", m.column[22] - m.column[20], 8);
        check("the skipped MOVE left bitplane DMA off", rigel_custom_read16(m.ctx, 0x002u) & 0x0100, 0);
    }
    if (failed) {
        printf("columns of the list's words:");
        for (i = 0; i < WORDS; ++i)
            printf(" %d", m.column[i]);
        printf("\n");
    } else {
        printf("PASS MOVE every 4 clocks, WAIT already true and SKIP 8\n");
    }

    rigel_destroy(m.ctx);
    return failed;
}
