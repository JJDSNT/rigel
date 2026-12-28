#include "agnus/mmio/agnus_mmio.h"

#include <stddef.h>
#include "agnus/agnus_config.h"
#include "agnus/bitplanes/bitplane_pointers.h"
#include "agnus/copper/copper_regs.h"
#include "agnus/dma/sprite_dma.h"
#include "agnus/mmio/agnus_regs.h"

#include "agnus/timing/raster.h"
#include "agnus/timing/slot_scheduler.h"
#include "core/rigel_context.h"
#include "domains/blitter/blitter_domain.h"
#include "domains/dma/dma_domain.h"
#include "paula/paula_state.h"
#include "rigel/rigel_custom.h"

void rigel_agnus_mmio_write_impl(RigelContext *ctx, rigel_u32 addr, rigel_u16 value)
{
    if (ctx == NULL) {
        return;
    }

    if (rigel_blitter_domain_owns_reg(addr)) {
        if (addr == AGNUS_BLTSIZE) {
            rigel_paula_clear_irq(
                &ctx->chipset.paula,
                BLITTER_INTREQ_BLIT
            );
        }
        rigel_blitter_domain_write_reg(&ctx->chipset.agnus.blitter, addr, value);
        rigel_context_write_reg(ctx, addr, value);
        return;
    }

    if (rigel_copper_regs_owns_reg(addr)) {
        rigel_copper_regs_write(ctx, addr, value);
        return;
    }

    switch (addr) {
    case RIGEL_REG_DMACON:
        rigel_dma_domain_write_dmacon(&ctx->chipset.agnus.dma, value);
        rigel_context_write_reg(
            ctx,
            addr,
            rigel_dma_domain_read_dmacon(&ctx->chipset.agnus.dma)
        );
        /* A channel must not miss a pulse shorter than a step. */
        rigel_paula_set_dmacon(
            &ctx->chipset.paula,
            rigel_dma_domain_read_dmacon(&ctx->chipset.agnus.dma)
        );
        agnus_slot_scheduler_invalidate(
            &ctx->chipset.agnus.scheduler,
            rigel_dma_domain_read_dmacon(&ctx->chipset.agnus.dma)
        );
        break;
    case RIGEL_REG_DDFSTRT:
        raster_set_ddfstrt(&ctx->chipset.agnus.raster, value);
        agnus_slot_scheduler_set_ddf(
            &ctx->chipset.agnus.scheduler,
            value,
            ctx->chipset.agnus.scheduler.ddfstop
        );
        /* DDFSTRT stores HPOS/2 (each unit = 2 lores pixels).
         * Compositor uses absolute lores pixel position, so multiply by 2. */
        ctx->chipset.denise.output.ddfstrt_lores =
            (rigel_u16)((ctx->chipset.agnus.scheduler.ddfstrt & 0x00FCu) << 1u);
        rigel_context_write_reg(ctx, addr, value);
        break;
    case RIGEL_REG_DDFSTOP:
        raster_set_ddfstop(&ctx->chipset.agnus.raster, value);
        agnus_slot_scheduler_set_ddf(
            &ctx->chipset.agnus.scheduler,
            ctx->chipset.agnus.scheduler.ddfstrt,
            value
        );
        rigel_context_write_reg(ctx, addr, value);
        break;
    case AGNUS_VPOSW:
        /* Bit 15 is the long frame bit. The high bits of the vertical
         * counter, in the same word, are not written: the beam stays
         * where it is. */
        ctx->chipset.agnus.beam.lof = (rigel_u8)(value >> 15);
        break;
    case RIGEL_REG_BEAMCON0:
        if (ctx->chipset.agnus.chip_rev == AGNUS_REV_ECS) {
            /* Minimal ECS policy: bit 5 selects PAL timing; other programmable
             * beam bits are retained as zero until their timing is modelled. */
            ctx->chipset.agnus.beamcon0 = (rigel_u16)(value & 0x0020u);
            rigel_agnus_set_video_std(
                &ctx->chipset.agnus,
                (value & 0x0020u) ? AGNUS_VIDEO_PAL : AGNUS_VIDEO_NTSC
            );
            rigel_context_write_reg(ctx, addr, ctx->chipset.agnus.beamcon0);
        }
        break;
    default:
        /* BPL1PTH-BPL6PTL */
        if (addr >= RIGEL_REG_BPL1PTH && addr <= RIGEL_REG_BPL6PTL && (addr & 1u) == 0u) {
            unsigned plane = (unsigned)((addr - RIGEL_REG_BPL1PTH) / 4u);
            agnus_slot_scheduler_t *sched = &ctx->chipset.agnus.scheduler;
            bool on_the_way = sched->bitplane_line_base_valid && plane < BITPLANE_COUNT;
            rigel_u32 done = on_the_way
                ? (rigel_u32)sched->bitplane_plane_words[plane] * 2u
                : 0u;

            /* While its line is being fetched the pointer has moved on:
             * the write lands on where it is now, and the words still to
             * come are read from the new address. Once the last word of
             * the line is in, the pointer has had its modulo as well, and
             * a write to one half must find it in the other. */
            if (on_the_way) {
                rigel_u32 now = sched->bitplane_line_base[plane] + done;

                if (done != 0u && !sched->bitplane_written_after_fetch[plane] &&
                    agnus_slot_scheduler_plane_line_done(sched, plane,
                                                         ctx->chipset.agnus.beam.hpos)) {
                    rigel_i16 mod = (rigel_i16)rigel_context_read_reg(
                        ctx, (plane & 1u) ? AGNUS_BPLMOD2 : AGNUS_BPLMOD1);

                    now = (rigel_u32)((int32_t)now + (int32_t)mod);
                }
                ctx->chipset.agnus.bplpt.bplpt[plane] = now & 0x001ffffeu;
            }
            if ((addr & 2u) == 0u)
                bplpt_set_hi(&ctx->chipset.agnus.bplpt, plane, value);
            else
                bplpt_set_lo(&ctx->chipset.agnus.bplpt, plane, value);
            if (on_the_way) {
                sched->bitplane_line_base[plane] =
                    (ctx->chipset.agnus.bplpt.bplpt[plane] - done) & 0x001ffffeu;
                sched->bitplane_written_after_fetch[plane] = true;
            }
        }
        /* SPR0PTH-SPR7PTL */
        if (addr >= AGNUS_SPR0PTH && addr <= AGNUS_SPR7PTL && (addr & 1u) == 0u) {
            unsigned sp = (unsigned)((addr - AGNUS_SPR0PTH) / 4u);
            if ((addr & 2u) == 0u)
                sprite_dma_set_ptr_hi(&ctx->chipset.agnus.sprite_dma, sp, value);
            else
                sprite_dma_set_ptr_lo(&ctx->chipset.agnus.sprite_dma, sp, value);
        }
        rigel_context_write_reg(ctx, addr, value);
        break;
    }
}
