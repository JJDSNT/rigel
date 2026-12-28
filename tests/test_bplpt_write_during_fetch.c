/*
 * A bitplane pointer written while its line is on the way.
 *
 * The write takes effect at once. While the line is being fetched, the
 * words still to come are read from the new address and the next line
 * goes on from where those ended. Once the last word of the line is in,
 * the pointer has already had its modulo: what is written then is where
 * the next line starts, as it is. Programs that change the pointers from
 * a copper list after the fetch has started count on both.
 *
 * A pointer is two registers. One of them written after the last word
 * leaves the other as the fetch and the modulo left it: the low half
 * keeps the modulo, the high half keeps the carry.
 */
#include "agnus/agnus_state.h"
#include "agnus/mmio/agnus_regs.h"
#include "rigel/rigel.h"

#include <stdio.h>

#define OLD_BASE   0x2000u
#define NEW_BASE   0x6000u
#define LATE_BASE  0x8000u
#define MODULO     0x0010u
#define LINE       100u
#define LATE_LINE  120u
#define READS      96u

struct machine {
    RigelContext *ctx;
    rigel_u16     ram[0x10000];
    int           armed;
    unsigned      count;
    rigel_u32     addr[READS];
    unsigned      line[READS];
};

static rigel_u16 ram_read16(void *opaque, rigel_u32 addr)
{
    struct machine *m = (struct machine *)opaque;

    if (m->armed && m->ctx != NULL && m->count < READS) {
        m->addr[m->count] = addr;
        m->line[m->count] = rigel_get_beam_geometry(m->ctx).vpos;
        m->count++;
    }
    return m->ram[(addr >> 1) & 0xffffu];
}

static void ram_write16(void *opaque, rigel_u32 addr, rigel_u16 value)
{
    struct machine *m = (struct machine *)opaque;

    m->ram[(addr >> 1) & 0xffffu] = value;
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

static void set_pointer(struct machine *m, rigel_u32 addr)
{
    rigel_custom_write16(m->ctx, AGNUS_BPL1PTH, (rigel_u16)(addr >> 16));
    rigel_custom_write16(m->ctx, AGNUS_BPL1PTH + 2u, (rigel_u16)addr);
}

/* Words read on a line, and the address of the first of them. */
static unsigned words_on(const struct machine *m, unsigned line, rigel_u32 *first)
{
    unsigned i, n = 0;

    for (i = 0; i < m->count; ++i) {
        if (m->line[i] != line)
            continue;
        if (n++ == 0 && first != NULL)
            *first = m->addr[i];
    }
    return n;
}

static int during_the_fetch(struct machine *m)
{
    unsigned before, after, next;
    rigel_u32 first_next = 0;
    int failed = 0;

    rigel_custom_write16(m->ctx, AGNUS_BPLMOD1, 0x0000u);
    run_to(m, LINE, 0u);
    set_pointer(m, OLD_BASE);
    m->count = 0;
    m->armed = 1;
    run_to(m, LINE, 0x80u);                                 /* some words of the line are in */
    before = m->count;
    set_pointer(m, NEW_BASE);
    run_to(m, LINE + 1u, 0x80u);
    m->armed = 0;

    after = words_on(m, LINE, NULL) - before;
    next = words_on(m, LINE + 1u, &first_next);
    if (before == 0 || after == 0 || next == 0) {
        printf("FAIL the line was not fetched as the test expects: %u words before the write, %u after, %u on the next line\n",
               before, after, next);
        return 1;
    }
    if (m->addr[before] != NEW_BASE) {
        printf("FAIL first word after the write read from %06x, expected %06x\n",
               (unsigned)m->addr[before], (unsigned)NEW_BASE);
        failed = 1;
    }
    if (first_next != NEW_BASE + after * 2u) {
        printf("FAIL next line starts at %06x, expected %06x (%u words after the write)\n",
               (unsigned)first_next, (unsigned)(NEW_BASE + after * 2u), after);
        failed = 1;
    }
    if (!failed)
        printf("PASS pointer written with %u words in: %u more from the new address, next line goes on from there\n",
               before, after);
    return failed;
}

static int after_the_fetch(struct machine *m)
{
    unsigned late, next, third;
    rigel_u32 first_next = 0, first_third = 0;
    int failed = 0;

    rigel_custom_write16(m->ctx, AGNUS_BPLMOD1, MODULO);
    run_to(m, LATE_LINE, 0u);
    set_pointer(m, OLD_BASE);
    run_to(m, LATE_LINE, 0xdcu);                            /* every word of the line is in */
    m->count = 0;
    m->armed = 1;
    set_pointer(m, LATE_BASE);
    run_to(m, LATE_LINE + 2u, 0x80u);
    m->armed = 0;

    late = words_on(m, LATE_LINE, NULL);
    next = words_on(m, LATE_LINE + 1u, &first_next);
    third = words_on(m, LATE_LINE + 2u, &first_third);
    if (late != 0 || next == 0 || third == 0) {
        printf("FAIL the lines were not fetched as the test expects: %u words after the write on its line, %u on the next, %u on the third\n",
               late, next, third);
        return 1;
    }
    if (first_next != LATE_BASE) {
        printf("FAIL pointer written after the last word: next line starts at %06x, expected %06x\n",
               (unsigned)first_next, (unsigned)LATE_BASE);
        failed = 1;
    }
    if (first_third != LATE_BASE + next * 2u + MODULO) {
        printf("FAIL the line after that starts at %06x, expected %06x (%u words and the modulo)\n",
               (unsigned)first_third, (unsigned)(LATE_BASE + next * 2u + MODULO), next);
        failed = 1;
    }
    if (!failed)
        printf("PASS pointer written after the last word: next line starts there, modulo only from the line after\n");
    return failed;
}

/* One half written after the last word of the line: the other half is the
 * pointer as twenty words and the modulo left it. */
static int one_half_after_the_fetch(struct machine *m, unsigned line, rigel_u32 start,
                                    unsigned reg, rigel_u16 value, rigel_u32 expected,
                                    const char *what)
{
    unsigned late, next;
    rigel_u32 first_next = 0;

    rigel_custom_write16(m->ctx, AGNUS_BPLMOD1, MODULO);
    run_to(m, line, 0u);
    set_pointer(m, start);
    run_to(m, line, 0xdcu);                                 /* every word of the line is in */
    m->count = 0;
    m->armed = 1;
    rigel_custom_write16(m->ctx, reg, value);
    run_to(m, line + 1u, 0x80u);
    m->armed = 0;

    late = words_on(m, line, NULL);
    next = words_on(m, line + 1u, &first_next);
    if (late != 0 || next == 0) {
        printf("FAIL the lines were not fetched as the test expects: %u words after the write on its line, %u on the next\n",
               late, next);
        return 1;
    }
    if (first_next != expected) {
        printf("FAIL %s written alone after the last word: next line starts at %06x, expected %06x\n",
               what, (unsigned)first_next, (unsigned)expected);
        return 1;
    }
    printf("PASS %s written alone after the last word: next line starts at %06x\n",
           what, (unsigned)first_next);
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
    m.ctx = rigel_create(&cfg);
    if (m.ctx == NULL)
        return 1;

    /* One low resolution plane, twenty words in a line. */
    rigel_custom_write16(m.ctx, AGNUS_DIWSTRT, 0x2c81u);
    rigel_custom_write16(m.ctx, AGNUS_DIWSTOP, 0xf4c1u);
    rigel_custom_write16(m.ctx, AGNUS_DDFSTRT, 0x0038u);
    rigel_custom_write16(m.ctx, AGNUS_DDFSTOP, 0x00d0u);
    rigel_custom_write16(m.ctx, AGNUS_BPLCON0, 0x1200u);
    rigel_custom_write16(m.ctx, AGNUS_DMACON, 0x8000u | 0x0200u | 0x0100u);

    run_to(&m, 200u, 0u);                                   /* into the next frame */
    failed |= during_the_fetch(&m);
    failed |= after_the_fetch(&m);
    /* $2ff0 and twenty words and the modulo is $3028: the high half alone. */
    failed |= one_half_after_the_fetch(&m, 140u, 0x002ff0u, AGNUS_BPL1PTH, 0x0001u,
                                       0x013028u, "the high half");
    /* $ffd0 and twenty words and the modulo is $10008: the low half alone. */
    failed |= one_half_after_the_fetch(&m, 160u, 0x00ffd0u, AGNUS_BPL1PTH + 2u, 0x6000u,
                                       0x016000u, "the low half");

    rigel_destroy(m.ctx);
    return failed;
}
