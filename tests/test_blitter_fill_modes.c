/*
 * The two area fill modes of the blitter.
 *
 * A fill runs along each row from the right. Every set bit of the source turns
 * the fill on or off. In the inclusive mode the bit that turns it off is still
 * filled, so a span keeps both its edges; in the exclusive mode it is not, so a
 * span loses its left edge. BLTCON1 can also start each row with the fill on.
 */
#include "agnus/blitter/blitter.h"
#include "agnus/mmio/agnus_regs.h"
#include "rigel/rigel.h"

#include <stdio.h>
#include <string.h>

#define SOURCE 0x0100u
#define TARGET 0x0200u
#define ROWS   6u

struct machine {
    RigelContext *ctx;
    rigel_u16     ram[0x1000];
};

static const rigel_u16 pattern[ROWS][2] = {
    { 0x0000u, 0x2400u }, { 0x0000u, 0x1800u }, { 0x0000u, 0x0100u },
    { 0x0100u, 0x0010u }, { 0x0000u, 0x2a00u }, { 0x0000u, 0x0000u },
};

static rigel_u16 ram_read16(void *opaque, rigel_u32 addr)
{
    return ((struct machine *)opaque)->ram[(addr >> 1) & 0xfffu];
}

static void ram_write16(void *opaque, rigel_u32 addr, rigel_u16 value)
{
    ((struct machine *)opaque)->ram[(addr >> 1) & 0xfffu] = value;
}

static int fill(struct machine *m, const char *name, rigel_u16 con1, const rigel_u32 *expected)
{
    int failed = 0;

    memset(m->ram, 0, sizeof(m->ram));
    memcpy(&m->ram[SOURCE >> 1], pattern, sizeof(pattern));
    rigel_custom_write16(m->ctx, AGNUS_BLTCON0, 0x09f0u);
    rigel_custom_write16(m->ctx, AGNUS_BLTCON1, con1);
    rigel_custom_write16(m->ctx, AGNUS_BLTAFWM, 0xffffu);
    rigel_custom_write16(m->ctx, AGNUS_BLTALWM, 0xffffu);
    rigel_custom_write16(m->ctx, AGNUS_BLTAMOD, 0u);
    rigel_custom_write16(m->ctx, AGNUS_BLTDMOD, 0u);
    rigel_custom_write16(m->ctx, AGNUS_BLTAPTH, 0u);
    rigel_custom_write16(m->ctx, AGNUS_BLTAPTL, SOURCE + ROWS * 4u - 2u);
    rigel_custom_write16(m->ctx, AGNUS_BLTDPTH, 0u);
    rigel_custom_write16(m->ctx, AGNUS_BLTDPTL, TARGET + ROWS * 4u - 2u);
    rigel_custom_write16(m->ctx, AGNUS_BLTSIZE, (rigel_u16)(ROWS << 6 | 2u));
    for (unsigned i = 0; i < 100000u; i++) {
        if ((rigel_custom_read16(m->ctx, 0x002u) & AGNUS_DMACON_BBUSY) == 0u)
            break;
        rigel_step(m->ctx, 1);
    }
    for (unsigned row = 0; row < ROWS; row++) {
        rigel_u32 got = (rigel_u32)m->ram[(TARGET >> 1) + row * 2u] << 16 | m->ram[(TARGET >> 1) + row * 2u + 1u];

        if (got != expected[row]) {
            printf("FAIL %s: %04x%04x gives %08lx, expected %08lx\n", name, pattern[row][0], pattern[row][1],
                   (unsigned long)got, (unsigned long)expected[row]);
            failed = 1;
        }
    }
    if (!failed)
        printf("PASS %s\n", name);
    return failed;
}

int main(void)
{
    static const rigel_u32 inclusive[ROWS] = {
        0x00003c00u, 0x00001800u, 0xffffff00u, 0x01fffff0u, 0xffffee00u, 0x00000000u
    };
    static const rigel_u32 exclusive[ROWS] = {
        0x00001c00u, 0x00000800u, 0xffffff00u, 0x00fffff0u, 0xffffe600u, 0x00000000u
    };
    static const rigel_u32 inclusive_on[ROWS] = {
        0xffffe7ffu, 0xffffffffu, 0x000001ffu, 0xff00001fu, 0x00003bffu, 0xffffffffu
    };
    static const rigel_u32 exclusive_on[ROWS] = {
        0xffffe3ffu, 0xfffff7ffu, 0x000000ffu, 0xff00000fu, 0x000019ffu, 0xffffffffu
    };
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

    failed |= fill(&m, "inclusive fill keeps both edges", 0x000au, inclusive);
    failed |= fill(&m, "exclusive fill drops the left edge", 0x0012u, exclusive);
    failed |= fill(&m, "inclusive fill, each row starting on", 0x000eu, inclusive_on);
    failed |= fill(&m, "exclusive fill, each row starting on", 0x0016u, exclusive_on);

    rigel_destroy(m.ctx);
    return failed;
}
