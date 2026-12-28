/*
 * The position a SKIP compares.
 *
 * A SKIP does not look at the beam when it is read: it looks a few clocks
 * later, and the question is how many. The first instruction of the list
 * after the vertical blank answers it, because its words are read at the
 * same two places of line 0 in every frame: with the second word $FFFF, a
 * first word of $000B skips the MOVE that follows and $000D does not. The
 * position the SKIP sees there is $0A, eight past the column where its
 * first word is read.
 *
 * The same distance holds wherever the SKIP is: after one or two MOVEs,
 * which move it four columns each, and after a WAIT, which puts its first
 * word on the column the WAIT names.
 *
 * Each row below is one place of the SKIP in the list and a run of first
 * words two apart; S is a MOVE that was skipped, w one that was written.
 */
#include "agnus/agnus_state.h"
#include "agnus/mmio/agnus_regs.h"
#include "rigel/rigel.h"

#include <stdio.h>
#include <string.h>

#define LIST      0x1000u
#define CASES     13u

struct machine {
    RigelContext *ctx;
    rigel_u16     ram[0x10000];
};

static rigel_u16 ram_read16(void *opaque, rigel_u32 addr)
{
    struct machine *m = (struct machine *)opaque;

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

/* The MOVE after the SKIP sets BLTPRI in DMACON, and DMACONR shows it.
 * Returns 1 when it was skipped. */
static int skipped(struct machine *m, rigel_u16 wait, unsigned moves, rigel_u16 first_word)
{
    rigel_u16 *list = &m->ram[LIST >> 1];
    unsigned i = 0, k;

    run_to_line(m, 200u);
    if (wait != 0u) {
        list[i++] = wait;
        list[i++] = 0xfffeu;
    }
    for (k = 0; k < moves; ++k) {
        list[i++] = 0x0180u;
        list[i++] = 0x0000u;
    }
    list[i++] = first_word;                                 /* the SKIP */
    list[i++] = 0xffffu;
    list[i++] = AGNUS_DMACON & 0x01feu;                     /* the MOVE it may skip */
    list[i++] = 0x8400u;
    list[i++] = 0xffffu;                                    /* end of list */
    list[i++] = 0xfffeu;
    rigel_custom_write16(m->ctx, AGNUS_DMACON, 0x0400u);
    run_to_line(m, 0u);
    run_to_line(m, 120u);
    return (rigel_custom_read16(m->ctx, 0x002u) & 0x0400u) == 0u;
}

static int row(struct machine *m, const char *where, rigel_u16 wait, unsigned moves,
               rigel_u16 from, const char *expected)
{
    char got[CASES + 1u];
    unsigned i;

    for (i = 0; i < CASES; ++i)
        got[i] = skipped(m, wait, moves, (rigel_u16)(from + i * 2u)) ? 'S' : 'w';
    got[CASES] = 0;
    if (strcmp(got, expected) != 0) {
        printf("FAIL %s, first words $%04X to $%04X: %s, expected %s\n",
               where, (unsigned)from, (unsigned)(from + (CASES - 1u) * 2u), got, expected);
        return 1;
    }
    return 0;
}

int main(void)
{
    static struct machine m;
    rigel_config_t cfg = { 0 };
    int failed = 0;

    cfg.chip_ram.opaque = &m;
    cfg.chip_ram.read16 = ram_read16;
    cfg.chip_ram.write16 = ram_write16;
    cfg.cycle_exact = true;
    m.ctx = rigel_create(&cfg);
    if (m.ctx == NULL)
        return 1;

    m.ram[LIST >> 1] = 0xffffu;
    m.ram[(LIST >> 1) + 1u] = 0xfffeu;
    rigel_custom_write16(m.ctx, AGNUS_COP1LCH, 0x0000u);
    rigel_custom_write16(m.ctx, AGNUS_COP1LCH + 2u, LIST);
    rigel_custom_write16(m.ctx, AGNUS_DMACON, 0x8000u | 0x0200u | 0x0080u);
    run_to_line(&m, 200u);
    run_to_line(&m, 3u);

    /* First in the list: $0007 $0009 $000B skip, $000D is the first that does not. */
    failed |= row(&m, "first instruction of the frame", 0u, 0u, 0x0007u, "SSSwwwwwwwwww");
    failed |= row(&m, "one MOVE before it", 0u, 1u, 0x0007u, "SSSSSwwwwwwww");
    failed |= row(&m, "two MOVEs before it", 0u, 2u, 0x0007u, "SSSSSSSwwwwww");
    /* After a WAIT for column $40 of line 40: up to $2849. */
    failed |= row(&m, "after a WAIT for column $40", 0x2841u, 0u, 0x2841u, "SSSSSwwwwwwww");
    failed |= row(&m, "after that WAIT and a MOVE", 0x2841u, 1u, 0x2841u, "SSSSSSSwwwwww");
    failed |= row(&m, "after a WAIT for column $80", 0x2881u, 0u, 0x2881u, "SSSSSwwwwwwww");
    /* After a WAIT for the start of line 40: up to $280B, as at the start of the frame. */
    failed |= row(&m, "after a WAIT for the start of a line", 0x2801u, 0u, 0x2801u, "SSSSSSwwwwwww");

    if (!failed)
        printf("PASS a SKIP compares the position eight past the column of its first word\n");

    rigel_destroy(m.ctx);
    return failed;
}
