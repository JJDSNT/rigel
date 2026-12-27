#include "domains/copper/copper_domain.h"

#include <stddef.h>

enum {
    RIGEL_DMACON_COPEN = 0x0080u,
    RIGEL_DMACON_DMAEN = 0x0200u
};

/* Sentinel: no deadline contribution */
#define COPPER_DEADLINE_NONE ((rigel_u32)0xFFFFFFFFu)

void rigel_copper_domain_reset(copper_state_t *copper)
{
    copper_reset(copper);
}

void rigel_copper_domain_set_wait(copper_state_t *copper,
                                   rigel_u16 vpos, rigel_u16 hpos,
                                   rigel_u16 vpmask, rigel_u16 hpmask)
{
    if (copper == NULL) {
        return;
    }

    copper->wait_vpos   = vpos;
    copper->wait_hpos   = hpos;
    copper->wait_vpmask = vpmask;
    copper->wait_hpmask = hpmask;
    copper->waiting     = true;
}

void rigel_copper_domain_jump1(copper_state_t *copper)
{
    if (copper == NULL) {
        return;
    }

    copper->program_counter = copper->cop1lc;
    copper->triggered     = false;
    copper->event_latched = false;
    copper->fetch_pending = true;
    copper->waiting       = false;
    copper->second_word   = false;
    copper->hold          = 1;      /* the jump cycle, then the first word */
    copper->skip_pending  = false;
    copper->suppress_move = false;
}

void rigel_copper_domain_jump2(copper_state_t *copper)
{
    if (copper == NULL) {
        return;
    }

    copper->program_counter = copper->cop2lc;
    copper->triggered     = false;
    copper->event_latched = false;
    copper->fetch_pending = true;
    copper->waiting       = false;
    copper->second_word   = false;
    copper->hold          = 1;      /* the jump cycle, then the first word */
    copper->skip_pending  = false;
    copper->suppress_move = false;
}

void rigel_copper_domain_vbl_reload(copper_state_t *copper)
{
    copper_vbl_reload(copper);
}

/* Within the current line only: at its end the vertical comparison changes, and with
 * eight bits it starts again at line 256. */
rigel_u32 rigel_copper_domain_cycles_to_wait(const copper_state_t *copper,
                                              const beam_state_t *beam)
{
    rigel_u16 vertical;
    rigel_u16 target;

    if (copper == NULL || beam == NULL || !copper->waiting || copper->stopped_until_vbl)
        return COPPER_DEADLINE_NONE;

    if (copper->hold == 0u &&
        copper_beam_cmp(beam->vpos, copper_compare_hpos(beam->hpos, beam->line_clocks),
                        copper->wait_vpos, copper->wait_hpos,
                        copper->wait_vpmask, copper->wait_hpmask))
        return 0;
    if (copper->hold != 0u)
        return 1;

    vertical = (rigel_u16)(beam->vpos & copper->wait_vpmask);
    target = (rigel_u16)(copper->wait_vpos & copper->wait_vpmask);
    if (vertical != target)
        return (rigel_u32)(beam->line_clocks - beam->hpos);

    /* The first position to the right that satisfies the horizontal comparison. The copper
     * compares up to four clocks before the beam is there, and no clock sooner than that
     * matters to anyone. */
    for (target = (rigel_u16)(beam->hpos + 1u); target < beam->line_clocks; ++target) {
        if ((target & copper->wait_hpmask & 0xFEu) >= (copper->wait_hpos & copper->wait_hpmask & 0xFEu))
            break;
    }
    return (rigel_u32)(target - beam->hpos) > 4u ? (rigel_u32)(target - beam->hpos) - 4u : 1u;
}

void rigel_copper_domain_clock(copper_state_t *copper, const dma_state_t *dma)
{
    if (copper == NULL || dma == NULL) {
        return;
    }

    copper->triggered = false;
    copper->enabled = (dma->dmacon & (RIGEL_DMACON_DMAEN | RIGEL_DMACON_COPEN))
        == (RIGEL_DMACON_DMAEN | RIGEL_DMACON_COPEN);
}

void rigel_copper_domain_step(copper_state_t *copper, const beam_state_t *beam,
                              const dma_state_t *dma, bool blitter_busy)
{
    bool enabled;

    if (copper == NULL || beam == NULL || dma == NULL) {
        return;
    }

    copper->triggered = false;
    enabled = (dma->dmacon & (RIGEL_DMACON_DMAEN | RIGEL_DMACON_COPEN))
        == (RIGEL_DMACON_DMAEN | RIGEL_DMACON_COPEN);
    copper->enabled = enabled;

    if (!enabled || !copper->waiting) {
        return;
    }
    if (copper->wait_blitter && blitter_busy) {
        return;
    }

    if (copper_beam_cmp(beam->vpos, beam->hpos,
                        copper->wait_vpos, copper->wait_hpos,
                        copper->wait_vpmask, copper->wait_hpmask)) {
        copper->waiting         = false;
        copper->wait_blitter    = false;
        copper->program_counter += 4u;
        copper->triggered       = true;
        copper->event_latched   = true;
        copper->fetch_pending   = true;
    }
}
