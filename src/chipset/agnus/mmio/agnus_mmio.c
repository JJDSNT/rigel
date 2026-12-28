#include "agnus/mmio/agnus_mmio.h"

#include "agnus/copper/copper_regs.h"
#include "agnus/mmio/agnus_regs.h"
#include "domains/copper/copper_domain.h"
#include "domains/blitter/blitter_domain.h"
#include "rigel/rigel_custom.h"

rigel_u16 rigel_agnus_mmio_read_impl(RigelContext *ctx, rigel_u32 addr);
void rigel_agnus_mmio_write_impl(RigelContext *ctx, rigel_u32 addr, rigel_u16 value);

bool rigel_agnus_mmio_has_reg(rigel_u32 addr)
{
    if (addr == RIGEL_REG_DMACON   ||
        addr == AGNUS_DMACONR      ||
        addr == RIGEL_REG_DDFSTRT  ||
        addr == RIGEL_REG_DDFSTOP  ||
        addr == AGNUS_VPOSR        ||
        addr == AGNUS_VHPOSR       ||
        addr == AGNUS_VPOSW) {
        return true;
    }

    /* BPL1PTH-BPL6PTL: 0x0E0-0x0F6 (even addresses) */
    if (addr >= RIGEL_REG_BPL1PTH && addr <= RIGEL_REG_BPL6PTL && (addr & 1u) == 0u) {
        return true;
    }

    /* SPR0PTH-SPR7PTL: 0x120-0x13E (even addresses) */
    if (addr >= AGNUS_SPR0PTH && addr <= AGNUS_SPR7PTL && (addr & 1u) == 0u) {
        return true;
    }

    if (addr == AGNUS_BPLMOD1 || addr == AGNUS_BPLMOD2 || addr == AGNUS_BEAMCON0) {
        return true;
    }

    if (rigel_copper_regs_owns_reg(addr)) {
        return true;
    }

    return rigel_blitter_domain_owns_reg(addr);
}

bool rigel_agnus_mmio_owns_reg(rigel_u32 addr)
{
    return rigel_agnus_mmio_has_reg(addr);
}

rigel_u16 rigel_agnus_mmio_read(RigelContext *ctx, rigel_u32 addr)
{
    return rigel_agnus_mmio_read_impl(ctx, addr);
}

void rigel_agnus_mmio_write(RigelContext *ctx, rigel_u32 addr, rigel_u16 value)
{
    rigel_agnus_mmio_write_impl(ctx, addr, value);
}
